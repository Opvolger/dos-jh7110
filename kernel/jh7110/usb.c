// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * USB host for keyboards and mice on the VisionFive 2 Lite: the Cadence controller of the JH7110
 * with its xHCI registers, hubs, and hot plug. See docs/usb.md.
 *
 * Nothing here waits, except usb_init: a chain of small state machines ("tasks") does one step
 * per usb_poll. Only one device is being set up at a time, as USB needs anyway.
 *
 * Written from the xHCI and USB specifications. The order of the xHCI start, the slot context for
 * devices behind hubs and the endpoint intervals follow U-Boot 2026.10, drivers/usb/host/xhci.c and
 * xhci-mem.c (GPL-2.0+; Copyright (C) 2008 Intel Corp., (C) 2013 Samsung Electronics Co.Ltd);
 * the USB 2.0 PHY follows drivers/phy/starfive/phy-jh7110-usb2.c (GPL-2.0+; Copyright (C) 2024
 * StarFive Technology Co., Ltd.).
 */
#include "usb.h"
#include "jh7110.h"

#ifdef USB_HOST_TEST
uint32_t rd(uint64_t addr);
void wr(uint64_t addr, uint32_t v);
uint64_t now(void);
#define mb() __sync_synchronize()
#else
static uint32_t rd(uint64_t addr) { return *(volatile uint32_t *)addr; }
static void wr(uint64_t addr, uint32_t v) { *(volatile uint32_t *)addr = v; }
static uint64_t now(void) { return csr_read(time); }
#define mb() asm volatile("fence iorw, iorw" ::: "memory")
#endif

#ifdef USB_DEBUG
#define debug(...) kprintf("USB: " __VA_ARGS__)
#else
#define debug(...) do { if (0) kprintf(__VA_ARGS__); } while (0)
#endif

#define SYSCRG_125M 0x1302017cul
#define SYS_SYSCON 0x13030000ul
#define SYS_PINS 0x13040000ul
#define STGCRG 0x10230000ul
#define STG_SYSCON 0x10240000ul
#define USB2_PHY 0x10200000ul
#define WRAPPER 0x10100000ul
#define XHCI 0x10110000ul

enum { MAX_SLOTS = 16, MAX_EP = 4, RING = 32, READS = 16, EVENTS = 256, MAX_SCRATCH = 32, REPORT = 64 };
enum { FULL = 1, LOW = 2, HIGH = 3 };
/* xHCI: TRB types and completion codes */
enum { NORMAL = 1, SETUP, DATA, STATUS, LINK = 6, ENABLE_SLOT = 9, DISABLE_SLOT, ADDRESS, CONFIGURE, EVALUATE,
       RESET_EP, STOP_EP, SET_DEQUEUE, TRANSFER_EVENT = 32, COMMAND_EVENT, PORT_EVENT };
enum { OK = 1, SHORT = 13, RING_STOPPED = 24, EP_STOPPED = 26, TIMEOUT = 255 };
#define TRB_IOC (1u << 5)
#define TRB_SHORT (1u << 2)		/* also an event after a short packet */
#define TRB_IMMEDIATE (1u << 6)
#define TRB_IN (1u << 16)

struct trb { volatile uint32_t w[4]; };
struct ring { struct trb *t; unsigned int next, cycle; };

struct ep {
	uint8_t kind, dci;			/* KIND_HUB or HID_*, 0 = unused; number in the contexts */
	uint8_t interface, address, interval;
	uint8_t failed, errors, dead;
	uint8_t leds;				/* what the keyboard shows now */
	int hid;
	uint16_t size;
	struct ring ring;
};
#define KIND_HUB 8

struct ports { uint32_t pending, given_up; };	/* a bit for each port */

/* The number of a device is its xHCI slot */
static struct dev {
	uint8_t used, gone, speed, level, port, root_port, tt_slot, tt_port;
	uint8_t hub_ports, tt_time, packet0;
	uint16_t vendor, product;
	uint32_t route;
	struct dev *parent;			/* hub, or NULL: root port */
	struct ring ring0;
	struct ep ep[MAX_EP];
	struct ports ports;			/* of a hub */
} devs[MAX_SLOTS + 1];

/* Memory that the controller reads and writes. It is coherent: no flushing. */
static struct trb rings[MAX_SLOTS + 1][MAX_EP + 1][RING] __attribute__((aligned(RING * 16)));
static struct trb cmd_trbs[RING] __attribute__((aligned(RING * 16)));
static struct trb events[EVENTS] __attribute__((aligned(EVENTS * 16)));
static uint8_t reports[MAX_SLOTS + 1][MAX_EP][RING][REPORT] __attribute__((aligned(REPORT)));
static uint8_t contexts[MAX_SLOTS + 1][2048] __attribute__((aligned(2048)));
static uint8_t input[4096] __attribute__((aligned(4096)));
static uint8_t scratch[MAX_SCRATCH][4096] __attribute__((aligned(4096)));
static uint64_t scratch_list[MAX_SCRATCH] __attribute__((aligned(256)));
static volatile uint64_t slots[MAX_SLOTS + 1] __attribute__((aligned(256)));
static uint64_t event_table[2] __attribute__((aligned(64)));
static uint8_t buf[512] __attribute__((aligned(512)));		/* data of control transfers */

static uint64_t op, irq_set, doorbells;		/* register blocks */
static int running, busy, masked, handled, idle, root_ports, ctx_size, want_leds;
static unsigned int event_next, event_cycle;
static struct ring cmd_ring;
static struct ports root;

static int passed(uint64_t since, unsigned int ms) { return now() - since >= (uint64_t)ms * TIMER_MS; }
static void change(uint64_t addr, uint32_t clear, uint32_t set) { wr(addr, (rd(addr) & ~clear) | set); }
static void wr64(uint64_t addr, uint64_t v) { wr(addr, v), wr(addr + 4, v >> 32); }

/* wait in usb_init; returns 0 if ok */
static int expect(uint64_t addr, uint32_t mask, uint32_t value, unsigned int ms, const char *what)
{
	uint32_t v;

	for (uint64_t t = now(); ((v = rd(addr)) & mask) != value;)
		if (passed(t, ms)) {
			kprintf("USB: %s failed (%lx = %x)\n", what, addr, v);
			return -1;
		}
	return 0;
}

static void failure(const char *why)
{
	uint32_t status = rd(op + 4);

	running = 0;
	wr(op, 0);
	for (int i = 1; i <= MAX_SLOTS; i++)
		for (int e = 0; devs[i].used && !devs[i].gone && e < MAX_EP; e++)
			if (devs[i].ep[e].kind && devs[i].ep[e].hid >= 0)
				hid_detach(devs[i].ep[e].kind, devs[i].ep[e].hid);
	kprintf("USB: %s (status %x), switched off\n", why, status);
}

/* ---- rings ---- */

static void ring_init(struct ring *r, struct trb *t)
{
	memset((void *)t, 0, RING * sizeof(*t));
	*r = (struct ring){ t, 0, 1 };
}

/* Returns the address of the entry. hold: the controller must not see it yet */
static uint64_t ring_add(struct ring *r, uint64_t data, uint32_t w2, uint32_t w3, int hold)
{
	struct trb *t = &r->t[r->next];

	t->w[0] = data;
	t->w[1] = data >> 32;
	t->w[2] = w2;
	mb();
	t->w[3] = w3 | (hold ? !r->cycle : r->cycle);
	if (++r->next == RING - 1) {			/* the last entry goes back to the start */
		struct trb *l = &r->t[r->next];

		l->w[0] = (uint64_t)r->t;
		l->w[1] = (uint64_t)r->t >> 32;
		l->w[2] = 0;
		mb();
		l->w[3] = LINK << 10 | 2 | r->cycle;	/* 2: from here the cycle bit is inverted */
		r->next = 0;
		r->cycle ^= 1;
	}
	return (uint64_t)t;
}

static uint64_t ring_position(struct ring *r) { return (uint64_t)&r->t[r->next] | r->cycle; }

static void doorbell(int slot, int target)
{
	mb();
	wr(doorbells + 4 * slot, target);
}

static void queue_read(struct dev *d, struct ep *e)
{
	uint8_t *b = reports[d - devs][e - d->ep][e->ring.next];

	ring_add(&e->ring, (uint64_t)b, e->size, NORMAL << 10 | TRB_IOC | TRB_SHORT, 0);
}

static void start_reads(struct dev *d, struct ep *e)
{
	for (int i = 0; i < READS; i++)
		queue_read(d, e);
	doorbell(d - devs, e->dci);
}

/* ---- tasks ---- */

/*
 * A task is a function that is called again and again until it returns 1. It goes on at the last
 * WAIT, so everything it has to remember is static, and there is no switch or second WAIT on one line.
 */
#define TASK static int at; switch (at) { case 0:
#define WAIT(condition) do { at = __LINE__; __attribute__((fallthrough)); case __LINE__: \
		if (!(condition)) return 0; } while (0)
#define DELAY(ms) do { start = now(); WAIT(passed(start, ms)); } while (0)
#define TASK_END } at = 0; return 1

static struct { int busy, stopped; uint32_t code, slot; uint64_t trb, start; } cmd;

static void command(int type, int slot, int dci, uint64_t data)
{
	cmd.busy = 1;
	cmd.stopped = 0;
	cmd.start = now();
	cmd.trb = ring_add(&cmd_ring, data, 0, type << 10 | dci << 16 | (uint32_t)slot << 24, 0);
	doorbell(0, 0);
}

static int command_task(void)
{
	TASK;
	WAIT(!cmd.busy || passed(cmd.start, 3000));
	if (cmd.busy) {					/* no answer: abort it */
		debug("command without answer\n");
		cmd.start = now();
		wr64(op + 0x18, 4);
		WAIT(cmd.stopped || passed(cmd.start, 1000));
		if (!cmd.stopped) {
			failure("controller does not answer");
			at = 0;
			return 0;
		}
		cmd.busy = 0;
		cmd.code = TIMEOUT;
	}
	TASK_END;
}
#define COMMAND(...) do { command(__VA_ARGS__); WAIT(command_task()); } while (0)

static struct { int busy, len, left; uint32_t code; uint64_t data, start; struct dev *d; } ctl;

static void control(struct dev *d, int type, int request, int value, int index, int len)
{
	struct ring *r = &d->ring0;
	struct trb *first = &r->t[r->next];
	int in = type & 0x80;

	ctl.d = d;
	ctl.busy = 1;
	ctl.len = len;
	ctl.left = 0;
	ctl.data = 0;
	ctl.start = now();
	ring_add(r, (uint64_t)len << 48 | (uint64_t)index << 32 | (uint32_t)value << 16 | request << 8 | type, 8,
		 SETUP << 10 | TRB_IMMEDIATE | (len ? in ? 3u << 16 : 2u << 16 : 0), 1);
	if (len)
		ctl.data = ring_add(r, (uint64_t)buf, len, DATA << 10 | (in ? TRB_IN | TRB_SHORT : 0), 0);
	ring_add(r, 0, 0, STATUS << 10 | TRB_IOC | (len && in ? 0 : TRB_IN), 0);
	mb();
	first->w[3] ^= 1;				/* now it may see the first one */
	doorbell(d - devs, 1);
}

/* afterwards ctl.code is OK or an error, and ctl.len is the number of bytes received */
static int control_task(void)
{
	TASK;
	WAIT(!ctl.busy || passed(ctl.start, 1000));
	if (ctl.busy) {
		ctl.busy = 0;
		ctl.code = TIMEOUT;
	}
	ctl.len -= ctl.left;
	if (ctl.code != OK) {
		debug("control transfer to device %d: error %u\n", (int)(ctl.d - devs), ctl.code);
		COMMAND(ctl.code == TIMEOUT ? STOP_EP : RESET_EP, ctl.d - devs, 1, 0);
		COMMAND(SET_DEQUEUE, ctl.d - devs, 1, ring_position(&ctl.d->ring0));
	}
	TASK_END;
}
#define CONTROL(...) do { control(__VA_ARGS__); WAIT(control_task()); } while (0)

/* ---- contexts ---- */

static uint32_t *input_context(int n) { return (uint32_t *)(input + n * ctx_size); }

/* n: 1 = slot, 2 = endpoint 0, ... so one more than in the output context */
static void slot_context(struct dev *d, int last)
{
	uint32_t *c = input_context(1);

	memset(input, 0, sizeof(input));
	c[0] = d->route | (uint32_t)d->speed << 20 | (d->hub_ports ? 1u << 26 : 0) | (uint32_t)last << 27;
	c[1] = (uint32_t)d->root_port << 16 | (uint32_t)d->hub_ports << 24;
	/* hubs with a translator for each port are used in their other mode, with one for all ports */
	c[2] = d->tt_slot | d->tt_port << 8 | d->tt_time << 16;
}

static void ep_context(int dci, int type, int size, int interval, struct ring *r)
{
	uint32_t *c = input_context(dci + 1);

	input_context(0)[1] |= 1u << dci;
	c[0] = interval << 16;
	c[1] = 3 << 1 | type << 3 | (uint32_t)size << 16;
	c[2] = ring_position(r);
	c[3] = (uint64_t)r->t >> 32;
	c[4] = type == 4 ? 8 : size | (uint32_t)size << 16;
}

static int last_dci(struct dev *d)
{
	int last = 1;

	for (int i = 0; i < MAX_EP; i++)
		if (d->ep[i].kind && d->ep[i].dci > last)
			last = d->ep[i].dci;
	return last;
}

/* exponent of the interval, in units of 125 us */
static int interval(int speed, int n)
{
	int e = 3;

	if (speed == HIGH)
		return n < 1 ? 0 : n > 16 ? 15 : n - 1;
	while (e < 10 && 2 << e <= n * 8)
		e++;
	return e;
}

/* find the hub, keyboard and mouse interfaces in the configuration in buf */
static void parse_configuration(struct dev *d, int len)
{
	int kind = 0, interface = 0, n = 0;

	for (int i = 0; i + 2 <= len && buf[i] >= 2 && i + buf[i] <= len; i += buf[i]) {
		const uint8_t *p = buf + i;

		if (p[1] == 4 && p[0] >= 9) {		/* interface; not its other settings */
			interface = p[2];
			kind = p[3] ? 0 : p[5] == 9 ? KIND_HUB : p[5] != 3 || p[6] != 1 ? 0 :
			       p[7] == 1 ? HID_KEYBOARD : p[7] == 2 ? HID_MOUSE : 0;
		} else if (p[1] == 5 && p[0] >= 7 && kind && (p[3] & 3) == 3 && p[2] & 0x80 && n < MAX_EP) {
			struct ep *e = &d->ep[n];
			int size = (p[4] | p[5] << 8) & 0x7ff;

			if (!(p[2] & 15) || !size || size > REPORT)
				continue;
			*e = (struct ep){ .kind = kind, .interface = interface, .address = p[2], .size = size,
				.dci = (p[2] & 15) * 2 + 1, .interval = interval(d->speed, p[6]), .hid = -1 };
			n++;
			kind = 0;
		}
	}
}

/* ---- ports ---- */

/* Status in the form of a hub; a root port is translated to it */
enum { CONNECTED = 1, ENABLED = 2, RESETTING = 16, LOW_SPEED = 0x200, HIGH_SPEED = 0x400 };
enum { SET_FEATURE = 3, CLEAR_FEATURE = 1, PORT_RESET = 4, PORT_POWER = 8, CHANGE = 16 };
static struct { struct dev *hub; int port, ok; uint32_t status, changes, raw; } port;

static uint64_t portsc(int n) { return op + 0x400 + 16 * (n - 1); }

/* Bits that keep their value when they are written back. Bit 1 would switch the port off! */
#define PORT_KEEP (1u << 9 | 3u << 14 | 7u << 25)
#define PORT_CHANGES (0x7fu << 17)

static int port_read(void)
{
	TASK;
	if (!port.hub) {
		uint32_t v = rd(portsc(port.port)), speed = v >> 10 & 15;

		port.ok = 1;
		port.raw = v & PORT_CHANGES;
		port.status = (v & 0x13) | (speed == LOW ? LOW_SPEED : speed == HIGH ? HIGH_SPEED : 0);
		if (speed > HIGH && v & 1)		/* SuperSpeed: not for us */
			port.status = 0;
		port.changes = (v >> 17 & 3) | (v >> 21 & 1) << 4;
	} else {
		CONTROL(port.hub, 0xa3, 0, 0, port.port, 4);
		port.ok = ctl.code == OK && ctl.len == 4;
		port.status = buf[0] | buf[1] << 8;
		port.changes = buf[2] | buf[3] << 8;
	}
	TASK_END;
}

static int port_clear(void)
{
	static int i;

	TASK;
	if (!port.hub) {
		change(portsc(port.port), ~PORT_KEEP, port.raw);	/* only what was seen */
	} else {
		for (i = 0; i < 5; i++)
			if (port.changes >> i & 1)
				CONTROL(port.hub, 0x23, CLEAR_FEATURE, CHANGE + i, port.port, 0);
	}
	TASK_END;
}

static int port_reset(void)
{
	static uint64_t start, begin;

	TASK;
	begin = now();
	if (!port.hub)
		change(portsc(port.port), ~PORT_KEEP, 1 << 4);
	else
		CONTROL(port.hub, 0x23, SET_FEATURE, PORT_RESET, port.port, 0);
	do {
		DELAY(10);
		WAIT(port_read());
	} while (port.ok && !(port.changes & RESETTING) && !passed(begin, 500));
	port.changes &= ENABLED | RESETTING;		/* a new device must stay noticed */
	if (!port.hub)
		change(portsc(port.port), ~PORT_KEEP, 1u << 21 | 1u << 18);
	else
		WAIT(port_clear());
	DELAY(10);
	WAIT(port_read());
	port.ok = port.ok && (port.status & (CONNECTED | ENABLED)) == (CONNECTED | ENABLED);
	TASK_END;
}

/* ---- devices ---- */

static struct dev *child(struct dev *hub, int n)
{
	for (int i = 1; i <= MAX_SLOTS; i++)
		if (devs[i].used && !devs[i].gone && devs[i].parent == hub && devs[i].port == n)
			return &devs[i];
	return NULL;
}

/* a device is unplugged, and everything behind it */
static void mark_gone(struct dev *d)
{
	d->gone = 1;
	for (int e = 0; e < MAX_EP; e++)
		if (d->ep[e].kind && d->ep[e].hid >= 0) {
			hid_detach(d->ep[e].kind, d->ep[e].hid);
			d->ep[e].hid = -1;
		}
	for (int i = 1; i <= MAX_SLOTS; i++)
		if (devs[i].used && !devs[i].gone && devs[i].parent == d)
			mark_gone(&devs[i]);		/* at most 6 levels */
}

static struct dev *find_gone(void)
{
	for (int i = 1; i <= MAX_SLOTS; i++)
		if (devs[i].used && devs[i].gone)
			return &devs[i];
	return NULL;
}

static int clean_up(void)
{
	static struct dev *d;
	static int e;

	TASK;
	while ((d = find_gone())) {
		for (e = 0; e < MAX_EP; e++)
			if (d->ep[e].kind && !d->ep[e].failed && !d->ep[e].dead)
				COMMAND(STOP_EP, d - devs, d->ep[e].dci, 0);
		COMMAND(DISABLE_SLOT, d - devs, 0, 0);
		slots[d - devs] = 0;
		d->used = 0;
	}
	TASK_END;
}

/* set up the device at port.hub, port.port: new_dev is the device, or NULL if it does not work */
static struct dev *new_dev;

static void fill_dev(struct dev *d)
{
	struct dev *hub = port.hub;

	memset(d, 0, sizeof(*d));
	d->used = 1;
	d->parent = hub;
	d->port = port.port;
	d->speed = port.status & LOW_SPEED ? LOW : port.status & HIGH_SPEED ? HIGH : FULL;
	d->packet0 = d->speed == LOW ? 8 : 64;
	d->root_port = hub ? hub->root_port : port.port;
	if (hub) {
		d->level = hub->level + 1;
		d->route = hub->route | (uint32_t)(port.port > 15 ? 15 : port.port) << 4 * hub->level;
		if (d->speed != HIGH) {			/* the nearest high speed hub translates */
			d->tt_slot = hub->speed == HIGH ? hub - devs : hub->tt_slot;
			d->tt_port = hub->speed == HIGH ? port.port : hub->tt_port;
		}
	}
	ring_init(&d->ring0, rings[d - devs][0]);
	memset(contexts[d - devs], 0, sizeof(contexts[0]));
	slots[d - devs] = (uint64_t)contexts[d - devs];
}

static int set_up(void)
{
	static struct dev *d;
	static int try, i, configuration;
	static uint64_t start;

	TASK;
	new_dev = NULL;
	for (try = 0; try < 3 && !new_dev; try++) {
		if (try)
			DELAY(100);
		WAIT(port_reset());
		if (!port.ok)
			continue;
		COMMAND(ENABLE_SLOT, 0, 0, 0);
		if (cmd.code != OK || !cmd.slot || cmd.slot > MAX_SLOTS)
			break;
		d = &devs[cmd.slot];
		fill_dev(d);

		slot_context(d, 1);
		input_context(0)[1] = 1;
		ep_context(1, 4, d->packet0, 0, &d->ring0);
		COMMAND(ADDRESS, d - devs, 0, (uint64_t)input);
		debug("port %d.%05x: slot %d, speed %d, address: %u\n", d->root_port, d->route,
		      (int)(d - devs), d->speed, cmd.code);
		if (cmd.code != OK)
			goto failed;
		DELAY(10);

		CONTROL(d, 0x80, 6, 0x100, 0, 8);
		if (ctl.code != OK || ctl.len < 8)
			goto failed;
		if (d->speed == FULL && buf[7] != d->packet0) {
			if (buf[7] != 8 && buf[7] != 16 && buf[7] != 32)
				goto failed;
			d->packet0 = buf[7];
			memset(input, 0, sizeof(input));
			ep_context(1, 4, d->packet0, 0, &d->ring0);
			COMMAND(EVALUATE, d - devs, 0, (uint64_t)input);
			if (cmd.code != OK)
				goto failed;
		}
		CONTROL(d, 0x80, 6, 0x100, 0, 18);
		if (ctl.code != OK || ctl.len < 18)
			goto failed;
		d->vendor = buf[8] | buf[9] << 8;
		d->product = buf[10] | buf[11] << 8;

		CONTROL(d, 0x80, 6, 0x200, 0, 9);
		if (ctl.code != OK || ctl.len < 9)
			goto failed;
		i = buf[2] | buf[3] << 8;
		configuration = buf[5];
		CONTROL(d, 0x80, 6, 0x200, 0, i > (int)sizeof(buf) ? (int)sizeof(buf) : i < 9 ? 9 : i);
		if (ctl.code != OK)
			goto failed;
		parse_configuration(d, ctl.len);
		if (!d->ep[0].kind) {			/* another kind of device: leave it alone */
			new_dev = d;
			break;
		}

		slot_context(d, last_dci(d));
		input_context(0)[1] = 1;
		for (i = 0; i < MAX_EP && d->ep[i].kind; i++) {
			struct ep *e = &d->ep[i];

			ring_init(&e->ring, rings[d - devs][i + 1]);
			ep_context(e->dci, 7, e->size, e->interval, &e->ring);
		}
		COMMAND(CONFIGURE, d - devs, 0, (uint64_t)input);
		if (cmd.code != OK)
			goto failed;
		CONTROL(d, 0, 9, configuration, 0, 0);
		if (ctl.code != OK)
			goto failed;

		if (d->ep[0].kind == KIND_HUB) {
			CONTROL(d, 0xa0, 6, 0x2900, 0, 9);
			if (ctl.code != OK || ctl.len < 7 || !buf[2] || d->level > 4)
				goto failed;
			d->hub_ports = buf[2] > 31 ? 31 : buf[2];
			d->tt_time = d->speed == HIGH ? buf[3] >> 5 & 3 : 0;
			configuration = buf[5] * 2;	/* ms until the power is good */
			slot_context(d, last_dci(d));
			input_context(0)[1] = 1;
			COMMAND(CONFIGURE, d - devs, 0, (uint64_t)input);
			if (cmd.code != OK)
				goto failed;
			for (i = 1; i <= d->hub_ports; i++)
				CONTROL(d, 0x23, SET_FEATURE, PORT_POWER, i, 0);
			DELAY(configuration < 100 ? 100 : configuration);
			d->ports.pending = ((2u << d->hub_ports) - 1) & ~1u;
		}
		for (i = 0; i < MAX_EP && d->ep[i].kind; i++) {
			if (d->ep[i].kind != KIND_HUB) {
				/* boot protocol, but not for a mouse that tells what is in its reports; and reports only
				   when something changes. May be refused */
				configuration = 0;
				if (d->ep[i].kind == HID_MOUSE) {
					CONTROL(d, 0x81, 6, 0x2200, d->ep[i].interface, 255);
					configuration = hid_mouse_layout(buf, ctl.code == OK ? ctl.len : 0);
				}
				CONTROL(d, 0x21, 0x0b, configuration, d->ep[i].interface, 0);
				CONTROL(d, 0x21, 0x0a, 0, d->ep[i].interface, 0);
				d->ep[i].hid = hid_attach(d->ep[i].kind);
			}
			start_reads(d, &d->ep[i]);
		}
		new_dev = d;
		break;
failed:
		debug("set-up failed: command %u, transfer %u\n", cmd.code, ctl.code);
		mark_gone(d);
		WAIT(clean_up());
	}
	TASK_END;
}

/* something happened at port.hub, port.port */
static int port_task(void)
{
	static uint64_t start;
	static struct ports *ports;
	static uint32_t changes;
	struct dev *d;

	TASK;
	ports = port.hub ? &port.hub->ports : &root;
	if (port.port == 0) {				/* the hub itself: power, too much current */
		CONTROL(port.hub, 0x20, CLEAR_FEATURE, 0, 0, 0);
		CONTROL(port.hub, 0x20, CLEAR_FEATURE, 1, 0, 0);
		goto out;
	}
	WAIT(port_read());
	if (!port.ok)
		goto out;
	changes = port.changes;
	if (changes || !port.hub)
		WAIT(port_clear());
	d = child(port.hub, port.port);
	if (d && (changes & CONNECTED || (port.status & (CONNECTED | ENABLED)) != (CONNECTED | ENABLED))) {
		debug("device %d is gone\n", (int)(d - devs));
		mark_gone(d);
		WAIT(clean_up());
	}
	if (changes & CONNECTED || !(port.status & CONNECTED))
		ports->given_up &= ~(1u << port.port);
	if (!(port.status & CONNECTED) || ports->given_up >> port.port & 1 || child(port.hub, port.port))
		goto out;
	DELAY(100);					/* let the plug settle */
	WAIT(set_up());
	if (!new_dev)
		ports->given_up |= 1u << port.port;
out:
	/* there is no new event when a change bit was still set */
	if (!port.hub && rd(portsc(port.port)) & PORT_CHANGES)
		root.pending |= 1u << port.port;
	TASK_END;
}

/* ---- the task that does everything ---- */

static struct { enum { NOTHING, PORT, REPAIR, LEDS } what; struct dev *d; struct ep *e; } work;

static int find_work(void)
{
	int n;

	work.what = NOTHING;
	for (int i = 1; i <= MAX_SLOTS; i++) {
		struct dev *d = &devs[i];

		if (!d->used || d->gone)
			continue;
		for (int e = 0; e < MAX_EP && d->ep[e].kind; e++) {
			work.d = d;
			work.e = &d->ep[e];
			if (work.e->failed && !work.e->dead)
				return work.what = REPAIR;
			if (work.e->kind == HID_KEYBOARD && work.e->leds != want_leds)
				return work.what = LEDS;
		}
	}
	for (int i = 0; i <= MAX_SLOTS; i++) {
		struct ports *p = i ? &devs[i].ports : &root;

		if ((i && (!devs[i].used || devs[i].gone)) || !p->pending)
			continue;
		for (n = 0; !(p->pending >> n & 1); n++)
			;
		p->pending &= ~(1u << n);
		port.hub = i ? &devs[i] : NULL;
		port.port = n;
		return work.what = PORT;
	}
	return 0;
}

static int main_task(void)
{
	TASK;
	for (;;) {
		idle = 1;
		WAIT(find_work());
		idle = 0;
		if (work.what == PORT) {
			WAIT(port_task());
		} else if (work.what == LEDS) {
			work.e->leds = buf[0] = want_leds;
			CONTROL(work.d, 0x21, 9, 0x200, work.e->interface, 1);
		} else {
			COMMAND(RESET_EP, work.d - devs, work.e->dci, 0);
			COMMAND(SET_DEQUEUE, work.d - devs, work.e->dci, ring_position(&work.e->ring));
			CONTROL(work.d, 2, CLEAR_FEATURE, 0, work.e->address, 0);
			work.e->failed = 0;
			if (cmd.code != OK || ++work.e->errors > 3) {
				debug("device %d does not work any more\n", (int)(work.d - devs));
				work.e->dead = 1;
				if (work.e->hid >= 0)
					hid_detach(work.e->kind, work.e->hid);
				work.e->hid = -1;
			} else {
				start_reads(work.d, work.e);
			}
		}
	}
	TASK_END;
}

/* ---- events ---- */

static void transfer_event(uint64_t trb, uint32_t w2, uint32_t w3)
{
	unsigned int slot = w3 >> 24, dci = w3 >> 16 & 31, code = w2 >> 24;
	struct dev *d = &devs[slot];
	struct ep *e = d->ep;

	if (slot > MAX_SLOTS || !d->used || d->gone || (code >= EP_STOPPED && code <= EP_STOPPED + 2))
		return;
	if (dci == 1) {
		if (!ctl.busy || ctl.d != d)
			return;
		if (trb == ctl.data && (code == SHORT || code == OK)) {
			ctl.left = w2 & 0xffffff;	/* the status stage still follows */
			return;
		}
		ctl.code = code == SHORT ? OK : code;
		ctl.busy = 0;
		return;
	}
	for (int i = 0; i < MAX_EP && e->kind; i++, e++) {
		unsigned int n = (trb - (uint64_t)e->ring.t) / 16;

		if (e->dci != dci)
			continue;
		if (e->dead || e->failed)
			return;
		if ((code != OK && code != SHORT) || n >= RING - 1) {
			debug("device %u: read error %u\n", slot, code);
			e->failed = 1;
			return;
		}
		int len = e->size - (int)(w2 & 0xffffff);
		uint8_t *report = reports[slot][i][n];

		mb();
		e->errors = 0;
		if (e->kind == KIND_HUB) {
			for (int b = 0; b < len && b < 4; b++)
				d->ports.pending |= (uint32_t)report[b] << 8 * b;
			d->ports.pending &= (2u << d->hub_ports) - 1;
		} else if (e->hid >= 0) {
			hid_report(e->kind, e->hid, report, len);
		}
		queue_read(d, e);
		doorbell(slot, dci);
		return;
	}
}

/* handle what the controller reports; returns the number of events */
static int handle_events(int from_interrupt)
{
	int n;

	for (n = 0; n < EVENTS; n++) {
		struct trb *t = &events[event_next];
		uint32_t w3 = t->w[3];

		if ((w3 & 1) != event_cycle)
			break;
		mb();
		uint32_t w2 = t->w[2];
		uint64_t trb = t->w[0] | (uint64_t)t->w[1] << 32;

		switch (w3 >> 10 & 63) {
		case TRANSFER_EVENT:
			transfer_event(trb, w2, w3);
			break;
		case COMMAND_EVENT:
			if (w2 >> 24 == RING_STOPPED) {
				cmd.stopped = 1;
			} else if (cmd.busy && trb == cmd.trb) {
				cmd.code = w2 >> 24;
				cmd.slot = w3 >> 24;
				cmd.busy = 0;
			}
			break;
		case PORT_EVENT:
			if ((int)(t->w[0] >> 24) <= root_ports && t->w[0] >> 24)
				root.pending |= 1u << (t->w[0] >> 24);
			break;
		}
		if (++event_next == EVENTS) {
			event_next = 0;
			event_cycle ^= 1;
		}
	}
	if (n || from_interrupt)			/* 8: ready for the next interrupt */
		wr64(irq_set + 0x18, (uint64_t)&events[event_next] | 8);
	handled |= n;
	return n;
}

static void poll(int from_interrupt)
{
	uint64_t start;
	uint32_t status;

	if (!running || busy)
		return;
	busy = 1;
	status = rd(op + 4);
	if (status & (1 | 1 << 2 | 1 << 12)) {		/* halted, bus error, internal error */
		failure("controller stopped");
		busy = 0;
		return;
	}
	start = now();
	hid_tick(start);
	want_leds = key_lights();
	handle_events(from_interrupt);
	main_task();
	/* while a device is set up, use a little more time: else it takes seconds at 18.2 Hz */
	while (running && (cmd.busy || ctl.busy) && !passed(start, 2))
		if (handle_events(0))
			main_task();
	if (masked) {
		masked = 0;
		wr(irq_set, 3);
	}
	busy = 0;
}

void usb_poll(void) { poll(0); }

int usb_interrupt(void)
{
	int n;

	if (!running)
		return 0;
	if (busy) {			/* came during usb_poll: quiet until that is ready */
		masked = 1;
		wr(irq_set, 1);
		return 1;
	}
	wr(op + 4, 1 << 3);
	wr(irq_set, 3);
	poll(1);
	n = handled;			/* also what usb_poll did just before this interrupt */
	handled = 0;
	return n != 0;
}

/* ---- start ---- */

static int controller_on(void)
{
	uint64_t otg;
	int i;
	static const uint8_t clocks[] = { 0x10, 0x14, 0x04, 0x0c, 0x08, 0x18 };

	debug("pins, clocks (125 MHz divider %x)\n", rd(SYSCRG_125M));
	/* GPIO62 low: the wires go to the hub, not to the USB-C plug. GPIO26 high: 5 V on. */
	change(SYS_PINS + 0x7c, 0x7f << 16, 0);
	change(SYS_PINS + 0x3c, 0x3f << 16, 0);
	change(SYS_PINS + 0x58, 0x7f << 16, 1 << 16);
	change(SYS_PINS + 0x18, 0x3f << 16, 0);
	change(STG_SYSCON + 4, 0xff << 16, 0xda << 16);		/* host, PLL on */
	for (i = 0; i < (int)sizeof(clocks); i++)
		change(STGCRG + clocks[i], 0, 1u << 31);
	change(STGCRG + 0x74, 0, 0x780);			/* U-Boot has done this already */
	for (uint64_t t = now(); !passed(t, 1);)
		;
	change(STGCRG + 0x74, 0x780, 0);
	if (expect(STGCRG + 0x78, 0x780, 0x780, 10, "reset"))
		return -1;
	debug("PHY\n");
	change(USB2_PHY, 0, 1 << 1);
	change(USB2_PHY + 4, 0, 1 << 4);			/* keep-alive for low speed devices */
#ifdef USB3_PHY
	/* what U-Boot does; only needed when the controller does not start without it */
	wr(0x10210028, 0x91);
	wr(0x10210080, 0x0c);
	change(STG_SYSCON + 0x148, 3 << 20, 1 << 20);
	change(STG_SYSCON + 0x1f4, 3 << 2, 1 << 4);
	change(0x1021007c, 0, 1 << 4);
	change(SYS_SYSCON + 0x18, 1 << 17, 0);
#else
	change(SYS_SYSCON + 0x18, 0, 1 << 17);			/* USB 2.0 only */
#endif
	debug("wrapper\n");
	otg = rd(WRAPPER) ? WRAPPER + 0x10 : WRAPPER;		/* two versions of the registers */
	wr(WRAPPER + 0x40, 1);
	if (expect(otg + 4, 1 << 11 | 7 << 12, 2 << 12, 100, "host mode"))
		return -1;
	wr(otg, 0x0a);						/* give the bus to the host */
	return expect(otg + 4, 1 << 26, 1 << 26, 100, "xHCI start");
}

static int xhci_on(void)
{
	uint32_t cap, sizes, params;
	int i, scratchpads;

	debug("xHCI\n");
	cap = rd(XHCI);
	op = XHCI + (cap & 0xff);
	root_ports = rd(XHCI + 4) >> 24;
	sizes = rd(XHCI + 8);
	params = rd(XHCI + 0x10);
	doorbells = XHCI + (rd(XHCI + 0x14) & ~3u);
	irq_set = XHCI + (rd(XHCI + 0x18) & ~31u) + 0x20;
	ctx_size = params & 4 ? 64 : 32;
	scratchpads = (sizes >> 21 & 31) << 5 | sizes >> 27;
	debug("cap %x %x %x %x, %d byte contexts, %d scratchpads\n", cap, rd(XHCI + 4), sizes, params, ctx_size,
	      scratchpads);
	if (cap >> 16 < 0x90 || cap >> 16 > 0x200 || root_ports < 1 || scratchpads > MAX_SCRATCH ||
	    (!(params & 1) && (uint64_t)devs >> 32)) {
		kprintf("USB: unknown controller (%x, %x, %x)\n", cap, sizes, params);
		return -1;
	}
	if (root_ports > 31)
		root_ports = 31;

	change(op, 1, 0);
	if (expect(op + 4, 1, 1, 50, "xHCI halt"))
		return -1;
	change(op, 0, 2);
	if (expect(op, 2, 0, 500, "xHCI reset") || expect(op + 4, 1 << 11, 0, 500, "xHCI ready"))
		return -1;
	if (!(rd(op + 8) & 1)) {
		kprintf("USB: no 4 KB pages\n");
		return -1;
	}
	i = rd(XHCI + 4) & 0xff;
	wr(op + 0x38, i < MAX_SLOTS ? i : MAX_SLOTS);
	for (i = 0; i < scratchpads; i++)
		scratch_list[i] = (uint64_t)scratch[i];
	slots[0] = scratchpads ? (uint64_t)scratch_list : 0;
	ring_init(&cmd_ring, cmd_trbs);
	event_next = 0;
	event_cycle = 1;
	event_table[0] = (uint64_t)events;
	event_table[1] = EVENTS;
	mb();
	wr64(op + 0x30, (uint64_t)slots);
	wr64(op + 0x18, ring_position(&cmd_ring));
	wr(op + 0x14, 0);
	wr(irq_set + 8, 1);
	wr64(irq_set + 0x18, (uint64_t)events);
	wr64(irq_set + 0x10, (uint64_t)event_table);
	wr(irq_set + 4, 4000);				/* at most one interrupt per ms */
	wr(irq_set, 3);
	mb();
	change(op, 0, 1 | 1 << 2);
	if (expect(op + 4, 1, 0, 50, "xHCI run"))
		return -1;
	for (i = 1; i <= root_ports; i++) {
		change(portsc(i), ~PORT_KEEP, 1 << 9);
		root.pending |= 1u << i;
	}
	return 0;
}

void usb_init(void)
{
	uint64_t begin, last;
	uint32_t version;
	int n = 0;

	if (controller_on() || xhci_on())
		return;
	running = 1;
	begin = last = now();
	while (running && !passed(last, 500) && !passed(begin, 6000)) {
		usb_poll();
		if (!idle)
			last = now();
	}
	if (!running)
		return;
	irq_enable(USB_IRQ);
	version = rd(XHCI) >> 16;
	kprintf("USB: xHCI %x.%02x", version >> 8, version & 0xff);
	for (int i = 1; i <= MAX_SLOTS; i++)
		for (int e = 0; devs[i].used && !devs[i].gone && e < MAX_EP; e++) {
			if (devs[i].ep[e].hid < 0 || !devs[i].ep[e].kind || devs[i].ep[e].kind == KIND_HUB)
				continue;
			kprintf(", %s %04x:%04x", devs[i].ep[e].kind == HID_MOUSE ? "mouse" : "keyboard",
				(unsigned int)devs[i].vendor, (unsigned int)devs[i].product);
			n++;
		}
	kprintf(n ? "\n" : ", no keyboard or mouse\n");
}

/* The controller must not write to memory any more; the reset of the chip does the rest. */
void usb_stop(void)
{
	if (!running)
		return;
	running = 0;
	change(op, 1 | 1 << 2, 0);
	for (uint64_t t = now(); !(rd(op + 4) & 1) && !passed(t, 20);)
		;
}
