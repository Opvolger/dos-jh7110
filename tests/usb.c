// SPDX-License-Identifier: GPL-2.0-or-later
/* Host test of usb.c and hid.c with a fake JH7110 USB block, xHCI, hubs, keyboard and mouse. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

void usb_init(void); void usb_poll(void); void usb_stop(void); int usb_interrupt(void);
static int lights, connected; int key_lights(void) { return lights; } void mouse_connected(int y) { connected = y; }
static int csz = 32, v0, quiet, fault;		/* fault: see faults() */
static uint64_t t_now;
static char out[4096];
#define CHECK(c) do { if (!(c)) { printf("FAILED line %d: %s (time %.3f s, csz %d, fault %d)\n%s", __LINE__, #c, t_now / 4e6, csz, fault, out); exit(1); } } while (0)

void irq_enable(unsigned irq) { (void)irq; }
int kprintf(const char *f, ...)
{
	va_list a; char b[512];
	va_start(a, f); vsnprintf(b, sizeof b, f, a); va_end(a);
	if (strlen(out) + strlen(b) < sizeof out) strcat(out, b);
	if (!quiet) printf("  | %s", b);
	return 0;
}

/* ---- devices ---- */
enum { FULL = 1, LOW, HIGH };
struct fake { const char *name; int type, speed, mps, attached, addressed, config, protocol, idle, nports, leds;
	struct fake *parent; int pport, slot, tts;
	struct { int powered, enabled, change; struct fake *f; uint64_t done; } p[8];
	uint8_t q[64][8]; int qh, qt, qlen; int fail_reads, stall_idle, mute, fail_addr; };
enum { HUB, KBD, MOUSE, DISK };
static struct fake hub1 = { "hub1", HUB, HIGH, 64, .nports = 4 }, hub2 = { "hub2", HUB, HIGH, 64, .nports = 4, .tts = 1 },
	hub3 = { "hub3", HUB, FULL, 64, .nports = 4 },	/* full speed: the hub above it translates */
	kbd = { "kbd", KBD, LOW, 8, .qlen = 8, .stall_idle = 1 }, mouse = { "mouse", MOUSE, LOW, 8, .qlen = 4 },
	kbd2 = { "kbd2", KBD, FULL, 16, .qlen = 8 }, disk = { "disk", DISK, FULL, 64 };
static struct fake root;	/* p[1] = the root port */

static uint32_t regs_op[0x500 / 4], crg[64], rt[16], dcbaap[2];
static uint32_t phys[0x200], wrap[64], sys18, stg4, pins[64];

static int hub_pending(struct fake *h) { int m = 0; for (int i = 1; i <= h->nports; i++) if (h->p[i].change) m |= 1 << i; return m; }

static void forget(struct fake *f) { f->attached = f->addressed = f->config = f->slot = 0; f->qh = f->qt = 0; for (int i = 0; i < 8; i++) if (f->p[i].f) { struct fake *c = f->p[i].f; f->p[i].powered = f->p[i].enabled = 0; f->p[i].change = 0; c->addressed = c->config = 0; forget(c); } }

/* ---- xHCI ---- */
struct trb { uint32_t w[4]; };
static struct trb *ev_ring; static int ev_n, ev_i, ev_c = 1, ev_total, wraps, links;
static struct { int on; struct fake *f; struct { struct trb *t; int c, state; uint64_t next, period; int size; } ep[32]; } sl[256];
static struct trb *cr; static int crc_, cmd_dead;
#define PORTSC(n) regs_op[(0x400 + 0x10 * ((n) - 1)) / 4]

static void event(uint64_t p, uint32_t w2, uint32_t w3)
{
	CHECK(ev_ring);
	struct trb *t = &ev_ring[ev_i];
	/* the ring may not run over what the driver has not read */
	uint64_t erdp = (rt[6] & ~15u) | (uint64_t)rt[7] << 32;
	CHECK((uint64_t)&ev_ring[(ev_i + 1) % ev_n] != erdp);
	t->w[0] = p; t->w[1] = p >> 32; t->w[2] = w2; t->w[3] = w3 | ev_c;
	ev_total++;
	if (++ev_i == ev_n) ev_i = 0, ev_c ^= 1, wraps++;
	rt[0] |= 1; regs_op[1] |= 8;
}
static void port_event(void) { if (regs_op[0] & 1) event(1u << 24, 1u << 24, 34 << 10); }

static void plug(struct fake *h, int n, struct fake *f)
{
	struct fake *o = h->p[n].f;
	if (o) forget(o), o->parent = 0;
	h->p[n].f = f; h->p[n].enabled = 0;
	if (f) forget(f), f->attached = 1, f->parent = h, f->pport = n;
	if (h == &root) {
		PORTSC(1) = (PORTSC(1) & ~(3 | 15 << 10)) | 1 << 17 | !!f; port_event();
	} else if (h->p[n].powered) h->p[n].change |= 1;
}

static uint32_t *ctx(uint64_t base, int n) { return (uint32_t *)(base + n * csz); }

static struct trb *next_trb(struct trb **t, int *c)	/* follow links; NULL when empty */
{
	for (int i = 0; i < 3; i++) {
		if (((*t)->w[3] & 1) != (uint32_t)*c) return 0;
		if (((*t)->w[3] >> 10 & 63) != 6) { struct trb *r = (*t)++; return r; }
		CHECK(!((*t)->w[0] & 15)); links++;
		if ((*t)->w[3] & 2) *c ^= 1;
		*t = (struct trb *)((*t)->w[0] | (uint64_t)(*t)->w[1] << 32);
	}
	CHECK(!"links"); return 0;
}

static struct fake *resolve(uint32_t *s, int *tt_slot, int *tt_port)
{
	struct fake *f = root.p[1].f, *h = 0; int hp = 0; uint32_t r = s[0] & 0xfffff;
	CHECK((s[1] >> 16 & 255) == 1);
	for (; r; r >>= 4) {
		if (!f) return 0;
		CHECK(f->type == HUB && f->slot);
		/* the hub's own slot context must say hub, with its number of ports */
		uint32_t *hs = ctx(((uint64_t *)((uint64_t)dcbaap[1] << 32 | dcbaap[0]))[f->slot], 0);
		CHECK(hs[0] >> 26 & 1); CHECK((int)(hs[1] >> 24) == f->nports); CHECK(!(hs[0] >> 25 & 1));
		CHECK((r & 15) <= (uint32_t)f->nports);
		if (f->speed == HIGH) h = f, hp = r & 15;
		if (!f->p[r & 15].enabled) return 0;
		f = f->p[r & 15].f;
	}
	*tt_slot = f && f->speed != HIGH && h ? h->slot : 0; *tt_port = *tt_slot ? hp : 0;
	return f;
}

static void set_ep(int s, int dci, uint32_t *in, uint32_t *o)
{
	int type = in[1] >> 3 & 7;
	memcpy(o, in, 20); o[0] = (o[0] & ~7u) | 1;
	sl[s].ep[dci].t = (struct trb *)((in[2] & ~15ul) | (uint64_t)in[3] << 32);
	sl[s].ep[dci].c = in[2] & 1; sl[s].ep[dci].state = 1; sl[s].ep[dci].size = in[1] >> 16;
	CHECK((in[1] >> 1 & 3) == 3); CHECK(in[4] & 0xffff); CHECK(!(in[1] >> 8 & 255));
	CHECK(type == (dci == 1 ? 4 : 7));
	if (dci > 1) {
		int e = in[0] >> 16 & 255; struct fake *f = sl[s].f;
		CHECK(f->speed == HIGH ? e == 11 : e == 6);	/* bInterval 12 and 10 */
		CHECK((int)(in[4] >> 16) == sl[s].ep[dci].size);
		CHECK(sl[s].ep[dci].size == (f->type == HUB ? 1 : f->qlen));
		sl[s].ep[dci].period = 500ull << e; sl[s].ep[dci].next = t_now;
	}
}

static int command(struct trb *t, int *slot)
{
	int type = t->w[3] >> 10 & 63, s = t->w[3] >> 24, dci = t->w[3] >> 16 & 31, a, b;
	uint64_t in = t->w[0] | (uint64_t)t->w[1] << 32;
	uint64_t *dc = (uint64_t *)((uint64_t)dcbaap[1] << 32 | dcbaap[0]);
	*slot = s;
	if (type == 9) { for (s = 1; sl[s].on; s++); if (s > (int)regs_op[14]) return 9; memset(&sl[s], 0, sizeof sl[s]); sl[s].on = 1; *slot = s; return 1; }
	CHECK(s && s <= (int)regs_op[14]); if (!sl[s].on) return 11;
	uint32_t *ic = ctx(in, 0), *is = ctx(in, 1), *os = ctx(dc[s], 0);
	switch (type) {
	case 10: if (sl[s].f && sl[s].f->slot == s) sl[s].f->slot = sl[s].f->addressed = 0; sl[s].on = 0; return 1;
	case 11:
		CHECK(!(in & 15) && dc[s] && !(dc[s] & 63)); CHECK(ic[0] == 0 && ic[1] == 3); CHECK(is[0] >> 27 == 1);
		sl[s].f = resolve(is, &a, &b);
		if (!sl[s].f || !sl[s].f->attached || sl[s].f->mute) return 4;
		if (sl[s].f->parent == &root ? !(PORTSC(1) & 2) : !sl[s].f->parent->p[sl[s].f->pport].enabled) return 4;
		if (sl[s].f->fail_addr) { sl[s].f->fail_addr--; return 4; }
		CHECK(!sl[s].f->addressed);
		CHECK((int)(is[0] >> 20 & 15) == sl[s].f->speed);
		CHECK((int)(is[2] & 255) == a && (int)(is[2] >> 8 & 255) == b);
		CHECK((int)(ctx(in, 2)[1] >> 16) == (sl[s].f->speed == LOW ? 8 : 64));
		sl[s].f->addressed = 1; sl[s].f->slot = s; memcpy(os, is, 32); os[3] = 2u << 27 | s; set_ep(s, 1, ctx(in, 2), ctx(dc[s], 1)); return 1;
	case 13: CHECK(ic[1] == 2); sl[s].ep[1].size = ctx(in, 2)[1] >> 16; return 1;
	case 12:
		CHECK(ic[0] == 0 && ic[1] & 1);
		if (ic[1] == 1) { CHECK(sl[s].f->type == HUB); CHECK((int)(is[2] >> 16 & 3) == sl[s].f->tts); }
		memcpy(os, is, 12);
		for (a = 2, b = 1; a < 32; a++) if (ic[1] >> a & 1) set_ep(s, a, ctx(in, a + 1), ctx(dc[s], a)), b = a;
		if (ic[1] != 1) CHECK((int)(is[0] >> 27) == b); else CHECK(is[0] >> 27 == 3);
		return 1;
	case 14: if (sl[s].ep[dci].state != 2) return 19; sl[s].ep[dci].state = 3; return 1;
	case 15: if (sl[s].ep[dci].state != 1) return 19; sl[s].ep[dci].state = 3; return 1;
	case 16: if (sl[s].ep[dci].state != 3) return 19; sl[s].ep[dci].t = (struct trb *)(in & ~15ul); sl[s].ep[dci].c = in & 1; return 1;
	}
	CHECK(!"unknown command"); return 5;
}

static void run_commands(void)
{
	struct trb *t; int s, c;
	if (cmd_dead) return;
	while ((t = next_trb(&cr, &crc_))) { c = command(t, &s); event((uint64_t)t, (uint32_t)c << 24, 33 << 10 | (uint32_t)s << 24); }
}

/* returns -1 stall, -2 no answer, else number of bytes */
static int request(struct fake *f, uint8_t *s, uint8_t *d)
{
	int rt_ = s[0], rq = s[1], v = s[2] | s[3] << 8, x = s[4] | s[5] << 8, n = s[6] | s[7] << 8, l = 0;
	uint8_t b[256] = { 0 };
	if (f->mute) return -2;
	if (rt_ == 0x80 && rq == 6 && v == 0x100) {
		uint8_t dd[18] = { 18, 1, 0, 2, f->type == HUB ? 9 : 0, 0, 0, f->mps, 0x34, 0x12, f->type, 0xab, 0, 1, 0, 0, 0, 1 }; memcpy(b, dd, l = 18);
	} else if (rt_ == 0x80 && rq == 6 && v == 0x200) {
		uint8_t c[] = { 9, 2, 0, 0, 1, 1, 0, 0xa0, 50 }; memcpy(b, c, 9); l = 9;
		if (f->type == KBD) { uint8_t e[] = { 9, 4, 0, 0, 1, 3, 1, 1, 0, 9, 0x21, 0x10, 1, 0, 1, 0x22, 63, 0, 7, 5, 0x81, 3, 8, 0, 10,
			9, 4, 1, 0, 1, 3, 0, 0, 0, 7, 5, 0x82, 3, 4, 0, 10 }; memcpy(b + 9, e, sizeof e); l += sizeof e; b[4] = 2; }
		else if (f->type == DISK) { uint8_t e[] = { 9, 4, 0, 0, 2, 8, 6, 0x50, 0, 7, 5, 0x81, 2, 64, 0, 0, 7, 5, 2, 2, 64, 0, 0 }; memcpy(b + 9, e, sizeof e); l += sizeof e; }
		else { uint8_t e[] = { 9, 4, 0, 0, 1, f->type == HUB ? 9 : 3, f->type == HUB ? 0 : 1, f->type == HUB ? 1 : 2, 0, 7, 5, 0x81, 3, f->type == HUB ? 1 : f->qlen, 0, f->type == HUB ? 12 : 10 }; memcpy(b + 9, e, sizeof e); l += sizeof e; 
			if (f == &hub2) { e[3] = 1; e[7] = 2; memcpy(b + l, e, sizeof e); l += sizeof e; } }
		b[2] = l;
	} else if (rt_ == 0 && rq == 9) { CHECK(v == 1); f->config = 1; }
	else if (rt_ == 2 && rq == 1 && v == 0) { CHECK(x == 0x81); }
	else { CHECK(f->config);
		if (f->type == HUB) {
			if (rt_ == 0xa0 && rq == 6) { uint8_t h[9] = { 9, 0x29, f->nports, f->tts << 5, 0, 50, 100, 0, 0xff }; CHECK(v == 0x2900); memcpy(b, h, l = 9); }
			else if (rt_ == 0x20) ;
			else { CHECK(x >= 1 && x <= f->nports); typeof(f->p[0]) *p = &f->p[x];
				if (rt_ == 0x23 && rq == 3 && v == 8) { if (!p->powered) { p->powered = 1; if (p->f) p->f->attached = 1, p->change |= 1; } }
				else if (rt_ == 0x23 && rq == 3 && v == 4) { CHECK(p->powered); p->done = t_now + 40000; }
				else if (rt_ == 0x23 && rq == 1) { CHECK(v >= 16 && v <= 20); p->change &= ~(1 << (v - 16)); }
				else if (rt_ == 0xa3 && rq == 0) { CHECK(n == 4); int st = (p->powered && p->f) | p->enabled << 1 | (p->done > 0) << 4 | p->powered << 8 | (p->f ? p->f->speed == LOW ? 512 : p->f->speed == HIGH ? 1024 : 0 : 0);
					b[0] = st; b[1] = st >> 8; b[2] = p->change; l = 4; }
				else return -1; }
		} else { CHECK(x == 0);
			if (rt_ == 0x21 && rq == 0xb) { CHECK(v == (f->type == MOUSE)); f->protocol = 1; }
			else if (rt_ == 0x81 && rq == 6 && f->type == MOUSE) {	/* what is in a report: 3 buttons, X, Y, wheel */
				static const uint8_t what[] = { 5, 1, 9, 2, 0xa1, 1, 9, 1, 0xa1, 0, 5, 9, 0x19, 1, 0x29, 3, 0x15, 0, 0x25, 1, 0x95, 3, 0x75, 1,
					0x81, 2, 0x95, 1, 0x75, 5, 0x81, 1, 5, 1, 9, 0x30, 9, 0x31, 9, 0x38, 0x15, 0x81, 0x25, 0x7f, 0x75, 8, 0x95, 3, 0x81, 6, 0xc0, 0xc0 };
				CHECK(v == 0x2200); memcpy(b, what, l = sizeof what);
			}
			else if (rt_ == 0x21 && rq == 0xa) { if (f->stall_idle) return -1; }
			else if (rt_ == 0x21 && rq == 9) { CHECK(v == 0x200 && n == 1 && f->type == KBD); f->leds = d[0]; return 1; }
			else return -1; } }
	if (l > n) l = n;
	if (l) { CHECK(d); memcpy(d, b, l); }
	return l;
}

static void run_control(int s)
{
	struct trb *a, *b = 0, *c; uint8_t *data = 0; int n, r;
	typeof(sl[0].ep[1]) *e = &sl[s].ep[1];
	while (e->state == 1 && (a = next_trb(&e->t, &e->c))) {
		uint8_t *set = (uint8_t *)a;
		n = set[6] | set[7] << 8;
		CHECK((a->w[3] >> 10 & 63) == 2 && a->w[3] & 1 << 6 && a->w[2] == 8);
		CHECK((a->w[3] >> 16 & 3) == (uint32_t)(n ? set[0] & 0x80 ? 3 : 2 : 0));
		if (n) { b = next_trb(&e->t, &e->c); CHECK(b && (b->w[3] >> 10 & 63) == 3 && (b->w[2] & 0x1ffff) == (uint32_t)n); CHECK((b->w[3] >> 16 & 1) == set[0] >> 7);
			data = (uint8_t *)(b->w[0] | (uint64_t)b->w[1] << 32); CHECK(((uint64_t)data & 0xffff) + n <= 0x10000); }
		c = next_trb(&e->t, &e->c); CHECK(c && (c->w[3] >> 10 & 63) == 4 && c->w[3] & 32);
		CHECK((c->w[3] >> 16 & 1) == (n && set[0] & 0x80 ? 0u : 1u));
		if (!sl[s].f->attached || !sl[s].f->addressed) r = -3; else { CHECK(n <= 8 || e->size == sl[s].f->mps); r = request(sl[s].f, set, data); }
		uint32_t w3 = 32 << 10 | 1 << 16 | (uint32_t)s << 24;
		if (r == -2) return;
		if (r < 0) { e->state = 2; event((uint64_t)(b ? b : c), (r == -1 ? 6u : 4u) << 24 | n, w3); return; }
		if (r < n) { CHECK(b && b->w[3] & 4); event((uint64_t)b, 13u << 24 | (n - r), w3); }
		event((uint64_t)c, 1u << 24, w3);
		b = 0;
	}
}

static void tick(void)
{
	t_now += 4;
	if (!(regs_op[0] & 1)) return;
	for (struct fake **h = (struct fake *[]){ &hub1, &hub2, &hub3, 0 }; *h; h++) for (int i = 1; i <= (*h)->nports; i++) {
		typeof((*h)->p[0]) *p = &(*h)->p[i];
		if (p->done && t_now >= p->done) { p->done = 0; p->change |= 16; if (p->f) { p->enabled = 1; p->f->addressed = p->f->config = 0; } }
	}
	if (root.p[1].done && t_now >= root.p[1].done) { root.p[1].done = 0; PORTSC(1) = (PORTSC(1) & ~(1 << 4)) | 1 << 21; if (root.p[1].f) PORTSC(1) |= 2 | HIGH << 10, root.p[1].f->addressed = 0; port_event(); }
	for (int s = 1; s <= 16; s++) if (sl[s].on && sl[s].f) for (int d = 2; d < 32; d++) {
		typeof(sl[0].ep[1]) *e = &sl[s].ep[d]; struct fake *f = sl[s].f; struct trb *t; uint8_t rep[8]; int n = 0;
		if (e->state != 1 || t_now < e->next) continue;
		e->next = t_now + e->period;
		uint32_t w3 = 32 << 10 | (uint32_t)d << 16 | (uint32_t)s << 24;
		if (!f->attached || f->slot != s || f->fail_reads) { if (f->fail_reads) f->fail_reads--; if ((t = next_trb(&e->t, &e->c))) { e->state = 2; event((uint64_t)t, 4u << 24 | e->size, w3); } continue; }
		if (f->mute) continue;
		if (f->type == HUB) { rep[0] = hub_pending(f); n = !!rep[0]; }
		else if (f->qh != f->qt) { CHECK(f->protocol); memcpy(rep, f->q[f->qh % 64], n = f->qlen); }
		if (!n || !(t = next_trb(&e->t, &e->c))) continue;
		if (f->type != HUB) f->qh++;
		CHECK((t->w[3] >> 10 & 63) == 1 && t->w[3] & 32 && t->w[3] & 4); CHECK((int)(t->w[2] & 0x1ffff) == e->size);
		memcpy((void *)(t->w[0] | (uint64_t)t->w[1] << 32), rep, n);
		event((uint64_t)t, (n == e->size ? 1u : 13u) << 24 | (e->size - n), w3);
	}
}

/* ---- registers ---- */
static int powered(void) { uint32_t on = 1u << 31; return crg[4] & on && crg[5] & on && crg[1] & on && crg[3] & on && crg[2] & on && crg[6] & on && !(crg[29] & 0x780); }
uint64_t now(void) { tick(); return t_now; }

uint32_t rd(uint64_t a)
{
	tick();
	if (a >= 0x10230000 && a < 0x10230100) return a == 0x10230078 ? fault == 1 ? 0 : ~crg[29] : crg[(a - 0x10230000) / 4];
	if (a >= 0x13040000 && a < 0x13040100) return pins[(a - 0x13040000) / 4];
	if (a == 0x10240004) return stg4;
	if (a == 0x13030018) return sys18;
	if (a == 0x1302017c) return 0x80000013;
	CHECK(powered());			/* on the board: the bus hangs */
	if (a >= 0x10200000 && a < 0x10200800) return phys[(a - 0x10200000) / 4];
	if (a >= 0x10100000 && a < 0x10100100) { int st = v0 ? 4 : 0x14; int o = a - 0x10100000;
		if (o == 0) return v0 ? wrap[0] : 0x24;
		if (o == st) return fault == 2 ? 1 << 11 : (wrap[16] ? 2 << 12 : 1 << 11) | (wrap[v0 ? 0 : 4] == 0x0a && fault != 3 ? 1 << 26 : 0);
		return wrap[o / 4]; }
	CHECK(wrap[v0 ? 0 : 4] == 0x0a && fault != 3); CHECK(a >= 0x10110000 && a < 0x10113000);
	a -= 0x10110000;
	switch (a) { case 0: return fault == 4 ? 0xffffffff : 0x01000080; case 4: return 2u << 24 | 1 << 8 | 32; case 8: return 3u << 27; case 0x10: return 1 | (csz == 64) << 2; case 0x14: return 0x1000; case 0x18: return 0x2000; }
	if (a >= 0x80 && a < 0x580) { uint32_t v = regs_op[(a - 0x80) / 4]; if (a == 0x84) { v = (v & ~1u) | !(regs_op[0] & 1); if (fault == 5) v |= 1 << 11; if (fault == 6) v |= 1; } if (a == 0x88) v = 1; if (a == 0x98) v &= 8; return v; }
	if (a >= 0x2020 && a < 0x2040) return rt[(a - 0x2020) / 4];
	CHECK(!"read of unknown register"); return 0;
}

void wr(uint64_t a, uint32_t v)
{
	tick();
	if (a >= 0x10230000 && a < 0x10230100) { crg[(a - 0x10230000) / 4] = v; return; }
	if (a >= 0x13040000 && a < 0x13040100) { pins[(a - 0x13040000) / 4] = v; return; }
	if (a == 0x10240004) { stg4 = v; return; }
	if (a == 0x13030018) { sys18 = v; return; }
	CHECK(powered());
	if (a >= 0x10200000 && a < 0x10200800) { phys[(a - 0x10200000) / 4] = v; return; }
	if (a >= 0x10100000 && a < 0x10100100) { wrap[(a - 0x10100000) / 4] = v; return; }
	CHECK(a >= 0x10110000 && a < 0x10113000); a -= 0x10110000;
	if (a >= 0x1000 && a < 0x1000 + 4 * 33) { CHECK(regs_op[0] & 1); int s = (a - 0x1000) / 4; if (!s) { CHECK(v == 0); run_commands(); } else { CHECK(v == 1 || v == 3); if (sl[s].ep[v].state == 3) sl[s].ep[v].state = 1; if (v == 1) run_control(s); } return; }
	if (a >= 0x2020 && a < 0x2040) { int i = (a - 0x2020) / 4;
		if (i == 0) rt[0] = (v & 2) | (rt[0] & 1 & ~v); else if (i == 6) rt[6] = v & ~8u; else rt[i] = v;
		if (i == 5) { uint64_t *tab = (uint64_t *)(rt[4] | (uint64_t)rt[5] << 32); CHECK(!(rt[4] & 63) && rt[2] == 1); ev_ring = (struct trb *)tab[0]; ev_n = tab[1]; ev_i = 0; ev_c = 1; CHECK(!(tab[0] & 63) && ev_n >= 16); }
		return; }
	CHECK(a >= 0x80 && a < 0x580); a -= 0x80;
	if (a >= 0x400) { int n = (a - 0x400) / 16 + 1; CHECK(a % 16 == 0 && n <= 2);
		CHECK(!(v & 2)); CHECK(v & 1 << 9);
		uint32_t keep = PORTSC(n) & ~(v & 0x7f << 17); PORTSC(n) = keep;
		if (v & 1 << 4 && n == 1) { PORTSC(1) |= 1 << 4; PORTSC(1) &= ~2u; root.p[1].done = t_now + 200000; }
		return; }
	if (a == 0) { if (v & 2) { CHECK(!(regs_op[0] & 1)); memset(regs_op, 0, sizeof regs_op); PORTSC(1) = PORTSC(2) = 1 << 9; if (root.p[1].f) PORTSC(1) |= 1 | 1 << 17; if (fault == 7) regs_op[0] = 2; return; }
		if (v & 1 && !(regs_op[0] & 1)) { CHECK(ev_ring && cr && dcbaap[0] && regs_op[14]); uint64_t *dc = (uint64_t *)((uint64_t)dcbaap[1] << 32 | dcbaap[0]); CHECK(dc[0] && ((uint64_t *)dc[0])[2] && !(((uint64_t *)dc[0])[2] & 4095)); }
		regs_op[0] = v; return; }
	if (a == 4) { regs_op[1] &= ~v; return; }
	if (a == 0x18) { if (regs_op[0] & 1) { if (v & 4 && fault != 9) event(0, 24u << 24, 33 << 10); return; } CHECK(!(v & 62)); cr = (struct trb *)((uint64_t)cr >> 32 << 32 | (v & ~63u)); crc_ = v & 1; return; }
	if (a == 0x1c) { if (!(regs_op[0] & 1)) cr = (struct trb *)((uint64_t)(uint32_t)(uint64_t)cr | (uint64_t)v << 32); return; }
	if (a == 0x30 || a == 0x34) { dcbaap[(a - 0x30) / 4] = v; return; }
	CHECK(a == 0x38 || a == 0x14); regs_op[a / 4] = v;
}

/* ---- the BIOS side ---- */
static int use_irq;
static struct { int s, f; uint64_t t; } keys[4096]; static int nk, mx, my, mb_, mw, nm;
static int nested;
void key_event(int s, int f) { CHECK(nk < 4096);
	/* interrupts that come in the middle of usb_poll */
	if (use_irq && regs_op[0] & 1) { nested++; rt[0] |= 1; usb_interrupt(); CHECK(!(rt[0] & 3)); usb_poll(); } keys[nk].s = s; keys[nk].f = f; keys[nk++].t = t_now; }
void mouse_event(int x, int y, int b, int w) { mx += x; my += y; mb_ = b; mw += w; nm++; }

static void run(int ms)		/* the clock interrupt at 18.2 Hz, and optionally the USB interrupt */
{
	static int useless; static uint64_t next; uint64_t end = t_now + ms * 4000ull;
	while (t_now < end) { tick(); if (t_now >= next) { next = t_now + 219720; usb_poll(); }
		if (use_irq && (rt[0] & 3) == 3 && regs_op[0] & 4) { uint64_t t = t_now; useless = usb_interrupt() ? 0 : useless + 1; CHECK(useless < 5); CHECK(t_now - t < 40000); } }
}
static void report(struct fake *f, int n, ...) { va_list a; va_start(a, n); uint8_t *q = f->q[f->qt++ % 64]; memset(q, 0, 8); while (n--) *q++ = va_arg(a, int); va_end(a); }
#define KEY(i, sc, fl) CHECK(keys[i].s == (sc) && keys[i].f == (fl))
static int used_slots(void) { int n = 0; for (int i = 1; i < 256; i++) n += sl[i].on; return n; }

static void tree(void) { plug(&hub1, 2, &hub2); plug(&hub2, 1, &mouse); plug(&hub2, 3, &kbd); plug(&root, 1, &hub1); crg[29] = 0xffffffff; pins[31] = pins[15] = 0xffffffff; }

static void good(void)
{
	uint64_t t = t_now; char *p; int i, n;
	usb_init(); printf("  start: %.2f s, %d events\n", (t_now - t) / 4e6, ev_total);
	CHECK((p = strstr(out, "keyboard 1234:ab01")) && strstr(out, "mouse 1234:ab02")); CHECK(used_slots() == 4);
	CHECK(hub1.config && hub2.config && !(pins[31] & 0x7f0000) && !(pins[15] & 0x3f0000) && (pins[22] >> 16 & 127) == 1);
	CHECK(connected);
	/* A, shift, repeat not yet */
	report(&kbd, 3, 0, 0, 4); report(&kbd, 1, 0); run(300); CHECK(nk == 2); KEY(0, 0x1e, 0); KEY(1, 0x1e, 1);
	nk = 0; report(&kbd, 3, 2, 0, 0x4f); run(100); report(&kbd, 1, 0x10); run(200);	/* Shift+Right, then right Ctrl */
	CHECK(nk == 5); KEY(0, 0x2a, 0); KEY(1, 0x4d, 2); KEY(2, 0x2a, 1); KEY(3, 0x1d, 2); KEY(4, 0x4d, 3); report(&kbd, 1, 0); run(100); KEY(5, 0x1d, 3);
	nk = 0; report(&kbd, 3, 1, 0, 0x48); run(100); report(&kbd, 1, 0); run(100); report(&kbd, 3, 0, 0, 0x48); run(100); report(&kbd, 1, 0); run(100);
	CHECK(nk == 6); KEY(1, 0x46, 2); KEY(3, 0x46, 3); KEY(4, 0x45, 2); KEY(5, 0x45, 3);	/* Ctrl-Break, Pause */
	/* rollover: nothing changes but the modifiers */
	nk = 0; report(&kbd, 4, 0, 0, 4, 5); run(150); report(&kbd, 8, 1, 0, 1, 1, 1, 1, 1, 1); run(100); CHECK(nk == 3); KEY(2, 0x1d, 0);
	report(&kbd, 3, 0, 0, 5); run(150); CHECK(nk == 5); KEY(3, 0x1d, 1); KEY(4, 0x1e, 1); report(&kbd, 1, 0); run(100); CHECK(nk == 6);
	/* repeat */
	nk = 0; report(&kbd, 3, 0, 0, 0x1a); run(1500); report(&kbd, 1, 0); run(200);
	KEY(0, 0x11, 0); KEY(1, 0x11, 4); KEY(nk - 1, 0x11, 1); CHECK(nk > 14 && nk < 24); CHECK(keys[1].t - keys[0].t >= 1990000 && keys[1].t - keys[0].t < 2300000);
	printf("  repeat: first after %.0f ms, %d in 1 s\n", (keys[1].t - keys[0].t) / 4e3, nk - 2);
	/* all codes: pressed and released in balance */
	for (nk = 0, i = 4; i < 0x66; i++) { report(&kbd, 3, 0, 0, i); report(&kbd, 1, 0); run(60); } run(300);
	CHECK(nk == 2 * (0x66 - 4)); for (i = 0; i < nk; i += 2) CHECK(keys[i].s == keys[i + 1].s && keys[i + 1].f == (keys[i].f | 1));
	/* mouse, many times round the ring */
	for (n = i = 0; i < 3000; i++) { report(&mouse, 4, i & 1, i & 1 ? 3 : -1, -2, i == 7 ? -1 : 0); if (i % 5 == 4) run(60); } run(200);
	CHECK(nm == 3000 && mx == 3000 && my == -6000 && mw == -1 && mb_ == 1); report(&mouse, 3, 0, 0, 0); run(80); CHECK(!mb_);
	/* LEDs */
	lights = 6; run(300); CHECK(kbd.leds == 6);
	/* stop answering on the interrupt pipe, and recover */
	kbd.fail_reads = 2; run(700); nk = 0; report(&kbd, 3, 0, 0, 4); report(&kbd, 1, 0); run(300); CHECK(nk == 2);
	/* unplug with a key down: released */
	nk = 0; report(&kbd, 3, 1, 0, 6); run(100); CHECK(nk == 2); plug(&hub2, 3, 0); run(1500); CHECK(nk >= 4); CHECK(keys[nk - 1].f == 1 && keys[nk - 2].f == 1); CHECK(used_slots() == 3);
	for (i = 0; i < nk; i++) CHECK(!(keys[i].f & 4) || keys[i].t - keys[0].t < 6000000);
	/* full speed keyboard with 16 byte packets, a disk and one that fails the first time */
	kbd2.fail_addr = 1; plug(&hub2, 3, &kbd2); plug(&hub1, 4, &disk); run(3500); CHECK(used_slots() == 5); CHECK(kbd2.leds == 6);
	nk = 0; report(&kbd2, 3, 0, 0, 0x28); run(100); CHECK(nk == 1); KEY(0, 0x1c, 0); report(&kbd2, 1, 0); run(100); plug(&hub1, 4, 0); run(1000);
	/* a device that does not answer must not stop the others */
	mouse.mute = 1; plug(&hub2, 1, 0); run(800); CHECK(!connected); plug(&hub2, 1, &mouse); run(500); nk = 0; report(&kbd2, 3, 0, 0, 4); report(&kbd2, 1, 0); run(300); CHECK(nk == 2); run(6000); CHECK(used_slots() == 3);
	mouse.mute = 0; plug(&hub2, 1, 0); run(1000); plug(&hub2, 1, &mouse); run(3000); CHECK(used_slots() == 4);
	/* plug many times: whole tree and one device */
	for (i = 0; i < 12; i++) { plug(&hub1, 2, 0); run(1200); CHECK(used_slots() == 1); plug(&hub1, 2, &hub2); run(4500); CHECK(used_slots() == 4); }
	plug(&root, 1, 0); run(1500); CHECK(used_slots() == 0); plug(&root, 1, &hub1); run(6000); CHECK(used_slots() == 4);
	nk = 0; report(&kbd2, 3, 0, 0, 4); report(&kbd2, 1, 0); nm = 0; report(&mouse, 3, 0, 1, 1); run(300); CHECK(nk == 2 && nm == 1);
	/* a full speed hub with a low speed keyboard */
	plug(&hub1, 3, &hub3); plug(&hub3, 2, &kbd); run(5000); CHECK(used_slots() == 6);
	nk = 0; report(&kbd, 3, 0, 0, 4); report(&kbd, 1, 0); run(300); CHECK(nk == 2); plug(&hub1, 3, 0); run(1500); CHECK(used_slots() == 4);
	if (use_irq) CHECK(rt[0] & 2);
	t = t_now; usb_stop(); CHECK(!(regs_op[0] & 1)); n = ev_total; run(300); CHECK(ev_total == n);
	printf("  %d events, event ring round %d times, %d link TRBs followed\n", ev_total, wraps, links);
	if (use_irq) { CHECK(nested); printf("  %d interrupts during a poll\n", nested); }
}

int main(int c, char **v)
{
	csz = atoi(v[1]); v0 = atoi(v[2]); use_irq = atoi(v[3]); fault = c > 4 ? atoi(v[4]) : 0;
	printf("contexts %d, wrapper v%d, %s, fault %d\n", csz, !v0, use_irq ? "interrupts" : "polling only", fault);
	tree();
	if (!fault) { good(); printf("ok\n"); return 0; }
	uint64_t t = t_now;
	if (fault == 8 || fault == 9) cmd_dead = 1;
	if (fault == 10) plug(&root, 1, 0);
	if (fault == 11) hub1.mute = 1;
	usb_init(); printf("  returned after %.2f s\n", (t_now - t) / 4e6); CHECK(t_now - t < 7 * 4000000ull); CHECK(strstr(out, "USB:"));
	run(3000); lights = 1; usb_stop(); CHECK(!usb_interrupt()); printf("ok\n");
}
