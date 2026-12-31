// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * USB 2.0 host of the Milk-V Duo S (SG2000): the Synopsys DWC2 controller, hubs, hot plug, keyboards and
 * mice, the bulk endpoint of a DisplayLink adapter for dlink.c, and a sound card for ../pcm/pcm.c. See docs/milkv-duo-s.md.
 *
 * The hubs, ports and devices work as in ../xhci/usb.c, with small state machines ("tasks"). This
 * controller is simpler than xHCI: it has "host channels" that do one transfer each, and for slow devices
 * behind a fast hub we do both halves of the "split transactions" ourselves.
 *
 * The start of the controller and the split transactions follow U-Boot 2021.10, drivers/usb/host/dwc2.c
 * (GPL-2.0+; Copyright (C) 2012 Oleksandr Tymoshenko, (C) 2014 Marek Vasut), with the changes of Milk-V.
 */
#include "sg2000.h"
#include "../pcm/pcm.h"
#include "usb.h"

#ifdef USB_DEBUG
#define debug(...) kprintf("USB: " __VA_ARGS__)
#else
#define debug(...) do { if (0) kprintf(__VA_ARGS__); } while (0)
#endif

#define USB(r) REG32(0x04340000 + (r))
enum { GAHBCFG = 8, GUSBCFG = 0xc, GRSTCTL = 0x10, GINTSTS = 0x14, GINTMSK = 0x18, GRXFSIZ = 0x24, GNPTXFSIZ = 0x28,
       GSNPSID = 0x40, GHWCFG2 = 0x48, GHWCFG3 = 0x4c, GHWCFG4 = 0x50, HPTXFSIZ = 0x100, HCFG = 0x400, HFIR = 0x404,
       HFNUM = 0x408, HAINT = 0x414, HAINTMSK = 0x418, HPRT0 = 0x440, PCGCTL = 0xe00 };
/* of a channel */
#define CH(n, r) USB(0x500 + 0x20 * (n) + (r))
enum { HCCHAR = 0, HCSPLT = 4, HCINT = 8, HCINTMSK = 0xc, HCTSIZ = 0x10, HCDMA = 0x14 };
#define CH_ENABLE (1u << 31)
#define CH_DISABLE (1u << 30)
/* HCINT */
enum { DONE = 1, HALTED = 2, DMA_ERROR = 4, STALLED = 8, NAK = 16, ACK = 32, NYET = 64, NO_ANSWER = 128, BABBLE = 256,
       OVERRUN = 512, WRONG_TOGGLE = 1024 };
/* HPRT0. Writing 1 to PORT_ENABLED switches the port off! */
enum { PORT_CONNECT = 1, PORT_CONNECT_CHANGE = 2, PORT_ENABLED = 4, PORT_ENABLE_CHANGE = 8, PORT_OVER_CHANGE = 32,
       PORT_DO_RESET = 256, PORT_POWERED = 4096 };
#define PORT_KEEP (~(uint32_t)(PORT_CONNECT_CHANGE | PORT_ENABLED | PORT_ENABLE_CHANGE | PORT_OVER_CHANGE))

enum { MAX_DEVS = 16, MAX_EP = 4, REPORT = 64 };
enum { FULL = 1, LOW = 2, HIGH = 3 };
enum { DATA0 = 0, DATA1 = 2, SETUP = 3 };	/* PID in HCTSIZ */
enum { CONTROL_EP = 0, BULK_EP = 2, INTERRUPT_EP = 3 };
enum { KIND_HUB = 8, KIND_DISPLAY };

struct ep {
	uint8_t kind, address, interface, toggle, errors, dead, leds;
	uint16_t size, ms;			/* packet size; time between two polls */
	int hid;
	uint64_t next;				/* time of the next poll */
};
struct ports { uint32_t pending, given_up; };	/* a bit for each port */

/* The number of a device is its address */
static struct dev {
	uint8_t used, gone, speed, level, port, tt_hub, tt_port, hub_ports, packet0, configured;
	uint16_t vendor, product;
	struct dev *parent;			/* hub, or NULL: the port of the board */
	struct ep ep[MAX_EP];
	struct ports ports;			/* of a hub */
} devs[MAX_DEVS + 1];

static struct ports root;
static int running, busy, idle, want_leds, handled;
/* The DMA buffers. Nothing else may be in the same line of the cache */
static uint8_t buf[512] __attribute__((aligned(LINE)));		/* data of control transfers */
static uint8_t setup[LINE] __attribute__((aligned(LINE)));
static uint8_t report[REPORT] __attribute__((aligned(LINE)));

static uint64_t now(void) { return csr_read(time); }
static int passed(uint64_t since, unsigned ms) { return now() - since >= ms * TIMER_MS; }

/* ---- transfers ---- */

/*
 * Each kind of transfer has its own channel, so there are at most three at the same time. After an
 * interrupt of the channel (or when somebody looks) step() decides how it goes on.
 */
enum { CH_CONTROL, CH_REPORT, CH_BULK, CHANNELS };
enum { OK = 1, NOTHING_NEW, FAILED, STALL, TIMEOUT };
static struct xfer {
	int busy, result;
	struct dev *d;
	uint8_t address, ep, in, type, pid, errors, second;	/* second half of a split transaction */
	uint16_t size, frame;
	uint32_t dma, len, done, part;
	uint64_t start;
} xfers[CHANNELS];

static void go(int c)
{
	struct xfer *x = &xfers[c];
	uint32_t left = x->len - x->done, packets, v;
	int split = x->d->tt_hub != 0;

	if (split && left > x->size)
		left = x->size;
	if (left > 512 * 1000)				/* 1023 packets, 19 bits */
		left = 512 * 1000;
	packets = left ? (left + x->size - 1) / x->size : 1;
	x->part = x->in ? packets * x->size : left;	/* it can only receive complete packets */

	CH(c, HCINT) = 0x3fff;
	CH(c, HCINTMSK) = HALTED;
	CH(c, HCSPLT) = split ? 1u << 31 | (uint32_t)x->second << 16 | x->d->tt_hub << 7 | x->d->tt_port : 0;
	CH(c, HCTSIZ) = (uint32_t)x->pid << 29 | packets << 19 | x->part;
	CH(c, HCDMA) = x->dma + x->done;
	v = (uint32_t)x->address << 22 | 1 << 20 | x->type << 18 | (x->d->speed == LOW ? 1 << 17 : 0) | x->in << 15 |
	    x->ep << 11 | x->size;
	if (x->type == INTERRUPT_EP && !(USB(HFNUM) & 1))
		v |= 1u << 29;				/* in the next (micro)frame: that is an odd one */
	mb();
	CH(c, HCCHAR) = v | CH_ENABLE;
}

static void begin(int c, struct dev *d, int address, int ep, int in, int type, int pid, int size, const void *p,
		  uint32_t len)
{
	struct xfer *x = &xfers[c];

	if (len)
		in ? cache_flush(p, len) : cache_clean(p, len);
	*x = (struct xfer){ .busy = 1, .d = d, .address = address, .ep = ep, .in = in, .type = type, .pid = pid,
			    .size = size, .dma = (uint32_t)(uint64_t)p, .len = len, .start = now() };
	go(c);
}

static void finish(int c, int result)
{
	struct xfer *x = &xfers[c];

	if (x->in && x->len)
		cache_flush((void *)(uint64_t)x->dma, x->len);	/* what the CPU read ahead meanwhile is old */
	x->result = result;
	x->busy = 0;
}

static void stop_channel(int c)
{
	if (CH(c, HCCHAR) & CH_ENABLE) {
		CH(c, HCCHAR) |= CH_ENABLE | CH_DISABLE;
		for (uint64_t t = now(); !(CH(c, HCINT) & HALTED) && !passed(t, 2);)
			;
	}
	CH(c, HCINT) = 0x3fff;
}

/* stop a transfer that takes too long */
static void stop(int c)
{
	stop_channel(c);
	if (xfers[c].busy)
		finish(c, TIMEOUT);
}

static void step(int c)
{
	struct xfer *x = &xfers[c];
	uint32_t why = CH(c, HCINT), size = CH(c, HCTSIZ), left, n;

	if (!(why & HALTED))
		return;
	CH(c, HCINT) = 0x3fff;
	handled = 1;
	if (!x->busy)
		return;
	if (x->d->tt_hub && !x->second && !(why & (NO_ANSWER | STALLED | DMA_ERROR | BABBLE))) {
		if (why & ACK) {			/* the hub has the first half: ask for the result */
			x->second = 1;
			x->frame = USB(HFNUM);
		}
		go(c);					/* or no room in the hub: once more */
		return;
	}
	if (x->second && why & NYET && !(why & DONE)) {	/* the hub is not ready */
		/* of a report the result is there at once or never; the rest goes on in the hub until it is
		   ready, and may not be started again meanwhile */
		if (x->type == INTERRUPT_EP && ((USB(HFNUM) - x->frame) & 0x3fff) > 4) {
			x->second = 0;
			finish(c, NOTHING_NEW);
			return;
		}
		go(c);
		return;
	}
	x->second = 0;

	/* how far is it? For OUT the size in the register can be wrong, the number of packets is right */
	left = size & 0x7ffff;
	n = x->in ? x->part - left : why & DONE ? x->part :
	    ((x->part + x->size - 1) / x->size - (size >> 19 & 0x3ff)) * x->size;
	if (n > x->part)
		n = 0;
	if (why & DONE || n) {
		x->pid = size >> 29 & 3;
		x->done += n;
		x->errors = 0;
	}
	if (why & DONE) {
		if (x->done >= x->len || (x->in && n < x->part))	/* everything, or a short packet */
			finish(c, OK);
		else
			go(c);
	} else if (why & STALLED) {
		finish(c, STALL);
	} else if (why & (NO_ANSWER | DMA_ERROR | BABBLE | WRONG_TOGGLE)) {
		if (why & WRONG_TOGGLE && x->type == INTERRUPT_EP) {	/* we missed one: go on from here */
			x->pid ^= DATA1;
			finish(c, NOTHING_NEW);
		} else if (++x->errors >= 3 || why & (DMA_ERROR | BABBLE)) {
			debug("channel %d, device %d: error %x\n", c, x->address, why);
			finish(c, FAILED);
		} else {
			go(c);
		}
	} else if (x->type == INTERRUPT_EP) {		/* NAK: no key was pressed */
		finish(c, NOTHING_NEW);
	} else {
		go(c);
	}
}

static void step_all(void)
{
	uint32_t c = USB(HAINT);

	usb_sound_poll();
	for (int i = 0; i < CHANNELS; i++)
		if (c >> i & 1)
			step(i);
}

/* ---- the display ---- */

static struct { struct dev *d; struct ep *e; int failed, sent; } screen;	/* sent: look at the result */

void usb_bulk_start(const void *p, uint32_t len)
{
	if (!screen.d || screen.failed)
		return;
	screen.sent = 1;
	begin(CH_BULK, screen.d, screen.d - devs, screen.e->address & 15, 0, BULK_EP, screen.e->toggle,
	      screen.e->size, p, len);
}

int usb_bulk_wait(void)
{
	struct xfer *x = &xfers[CH_BULK];

	if (!screen.d || screen.failed)
		return -1;
	while (x->busy) {
		step_all();
		uart_interrupt();
		if (x->busy && (passed(x->start, 1000) || !(USB(HPRT0) & PORT_ENABLED)))
			stop(CH_BULK);
	}
	if (screen.sent) {
		screen.sent = 0;
		screen.e->toggle = x->pid;
		if (x->result != OK) {
			screen.failed = 1;
			return -1;
		}
		screen.e->errors = 0;
	}
	return 0;
}

/* ---- the sound card (USB Audio Class 1, full speed) ---- */

/*
 * One packet in each frame of 1 ms, never repeated. Behind a fast hub it is the first half of a split
 * transaction, without a second half. That has room for 188 bytes: enough for 45 frames at 44100 Hz.
 * The interrupt at the start of each microframe (125 us) is only on while there is sound.
 */
enum { CH_SOUND = CHANNELS, ALL_CHANNELS, SOF = 8, ISO_EP = 1, SOUND_BYTES = 45 * 4 };
static struct {
	struct dev *d;
	int on;
	uint8_t interface, setting, endpoint, control, unit;	/* unit: volume, or 0 */
	uint16_t size;
	uint32_t frame, tenth, missed;
} sound;
static int16_t packet[LINE * 3 / 2] __attribute__((aligned(LINE)));
_Static_assert(sizeof(packet) >= SOUND_BYTES, "sound packet");

static void sound_off(void)
{
	sound.on = 0;
	USB(GINTMSK) &= ~(uint32_t)SOF;
}

void usb_sound_poll(void)
{
	uint32_t v, micro, frame, number;
	int n, fast;

	if (!sound.on)
		return;
	number = USB(HFNUM) & 0x3fff;
	fast = !(USB(HPRT0) >> 17 & 3);			/* then it counts microframes */
	micro = fast ? number & 7 : 0;
	frame = fast ? number >> 3 : number;
	/* it goes out in the next microframe, and the hub needs time to pass it on in this frame */
	if (frame == sound.frame || micro > 4)
		return;
	if (CH(CH_SOUND, HCCHAR) & CH_ENABLE) {		/* the last one was not sent */
		CH(CH_SOUND, HCCHAR) |= CH_ENABLE | CH_DISABLE;
		return;
	}
	if (((frame - sound.frame) & (fast ? 0x7ff : 0x3fff)) != 1)
		sound.missed++;
	sound.frame = frame;
	n = 44;
	if (++sound.tenth == 10)
		sound.tenth = 0, n = 45;
	if (!pcm_take(packet, n)) {
		sound_off();
		debug("sound stops, %d times late\n", (int)sound.missed);
		return;
	}
	cache_clean(packet, sizeof(packet));
	CH(CH_SOUND, HCINT) = 0x3fff;
	CH(CH_SOUND, HCSPLT) = sound.d->tt_hub ? 1u << 31 | 3 << 14 | sound.d->tt_hub << 7 | sound.d->tt_port : 0;
	CH(CH_SOUND, HCTSIZ) = DATA0 << 29 | 1 << 19 | n * 4;
	CH(CH_SOUND, HCDMA) = (uint32_t)(uint64_t)packet;
	v = (uint32_t)(sound.d - devs) << 22 | 1 << 20 | ISO_EP << 18 | (sound.endpoint & 15) << 11 | sound.size;
	if (!(number & 1))
		v |= 1u << 29;				/* the next one is odd */
	mb();
	CH(CH_SOUND, HCCHAR) = v | CH_ENABLE;
}

void usb_sound_start(void)
{
	if (!sound.d || sound.on)
		return;
	sound.on = 1;
	sound.missed = 0;
	sound.frame = ~0u;
	USB(GINTSTS) = SOF;
	USB(GINTMSK) |= SOF;
}

/* a setting with 2 channels of 16 bits at 44100 Hz, in the configuration in buf */
static int parse_sound(struct dev *d, int len)
{
	int class = 0, good = 0, interface = 0, setting = 0, control = 0, source = 0;
	uint32_t units[8] = { 0 };

	if (sound.d || d->speed != FULL)
		return 0;
	sound.size = 0;
	for (int i = 0; i + 2 <= len && buf[i] >= 2 && i + buf[i] <= len; i += buf[i]) {
		const uint8_t *p = buf + i;

		if (p[1] == 4 && p[0] >= 9) {
			class = p[5] == 1 && !p[7] ? p[6] : 0;	/* 1 = control, 2 = data */
			interface = p[2], setting = p[3], good = 0;
			if (class == 1)
				control = interface;
		} else if (p[1] == 0x24 && class == 1) {
			if (p[2] == 3 && p[0] >= 9 && p[5] != 1)	/* the plug: what is before it? */
				source = p[7];
			if (p[2] == 6 && p[0] >= 7)
				units[p[3] >> 5] |= 1u << (p[3] & 31);
		} else if (p[1] == 0x24 && class == 2 && p[2] == 2 && p[0] >= 11) {
			if (p[3] != 1 || p[4] != 2 || p[5] != 2 || p[6] != 16)
				continue;
			for (int r = 0; r < (p[7] ? p[7] : 2) && 11 + 3 * r <= p[0]; r++) {
				int rate = p[8 + 3 * r] | p[9 + 3 * r] << 8 | p[10 + 3 * r] << 16;

				/* a list, or the lowest and the highest */
				good |= p[7] ? rate == 44100 : r ? rate >= 44100 ? 2 : 0 : rate <= 44100;
			}
			good = good == (p[7] ? 1 : 3);
		} else if (p[1] == 5 && p[0] >= 7 && good && !(p[2] & 0x80) && (p[3] & 3) == ISO_EP && !sound.size) {
			int size = (p[4] | p[5] << 8) & 0x7ff;

			if (size < SOUND_BYTES)
				continue;
			sound.interface = interface, sound.setting = setting;
			sound.endpoint = p[2], sound.size = size;
		}
	}
	sound.control = control;
	sound.unit = units[source >> 5] >> (source & 31) & 1 ? source : 0;
	return sound.size != 0;
}

/* ---- tasks, see ../xhci/usb.c ---- */

#define TASK static int at; switch (at) { case 0:
#define WAIT(condition) do { at = __LINE__; __attribute__((fallthrough)); case __LINE__: \
		if (!(condition)) return 0; } while (0)
#define DELAY(ms) do { start = now(); WAIT(passed(start, ms)); } while (0)
#define TASK_END } at = 0; return 1

static struct { struct dev *d; int address, in, len, result; } ctl;

static void control(struct dev *d, int address, int type, int request, int value, int index, int len)
{
	const uint8_t s[8] = { type, request, value, value >> 8, index, index >> 8, len, len >> 8 };

	ctl.d = d;
	ctl.address = address;
	ctl.in = type >> 7;
	ctl.len = len;
	memcpy(setup, s, 8);
	begin(CH_CONTROL, d, address, 0, 0, CONTROL_EP, SETUP, d->packet0, setup, 8);
}

/* afterwards ctl.result is OK or an error, and ctl.len is the number of bytes received */
static int control_task(void)
{
	static uint64_t start;
	static int in;				/* of the last part: the other direction */
	struct xfer *x = &xfers[CH_CONTROL];

	TASK;
	start = now();
	in = !ctl.in || !ctl.len;
	WAIT(!x->busy || passed(start, 1000));
	if (!x->busy && x->result == OK && ctl.len) {
		begin(CH_CONTROL, ctl.d, ctl.address, 0, ctl.in, CONTROL_EP, DATA1, ctl.d->packet0, buf, ctl.len);
		WAIT(!x->busy || passed(start, 1000));
		if ((int)x->done < ctl.len)
			ctl.len = x->done;
	}
	if (!x->busy && x->result == OK) {
		begin(CH_CONTROL, ctl.d, ctl.address, 0, in, CONTROL_EP, DATA1, ctl.d->packet0, buf, 0);
		WAIT(!x->busy || passed(start, 1500));
	}
	if (x->busy)
		stop(CH_CONTROL);
	ctl.result = x->result;
	TASK_END;
}
#define CONTROL_AT(...) do { control(__VA_ARGS__); WAIT(control_task()); } while (0)
#define CONTROL(d, ...) CONTROL_AT(d, (d) - devs, __VA_ARGS__)

/* ---- ports ---- */

enum { CONNECTED = 1, ENABLED = 2, RESETTING = 16, LOW_SPEED = 0x200, HIGH_SPEED = 0x400 };
enum { SET_FEATURE = 3, CLEAR_FEATURE = 1, PORT_RESET = 4, PORT_POWER = 8, CLEAR_TT_BUFFER = 8, CHANGE = 16 };
static struct { struct dev *hub; int port, ok; uint32_t status, changes; } port;

static int port_read(void)
{
	TASK;
	if (!port.hub) {				/* in the form of a hub */
		uint32_t v = USB(HPRT0), speed = v >> 17 & 3;

		port.ok = 1;
		port.status = (v & PORT_CONNECT ? CONNECTED : 0) | (v & PORT_ENABLED ? ENABLED : 0) |
			      (speed == 2 ? LOW_SPEED : speed == 0 ? HIGH_SPEED : 0);
		port.changes = (v & PORT_CONNECT_CHANGE ? CONNECTED : 0) | (v & PORT_ENABLE_CHANGE ? ENABLED : 0);
	} else {
		CONTROL(port.hub, 0xa3, 0, 0, port.port, 4);
		port.ok = ctl.result == OK && ctl.len == 4;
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
		USB(HPRT0) = (USB(HPRT0) & PORT_KEEP) | (port.changes & CONNECTED ? PORT_CONNECT_CHANGE : 0) |
			     (port.changes & ENABLED ? PORT_ENABLE_CHANGE : 0) | PORT_OVER_CHANGE;
	} else {
		for (i = 0; i < 5; i++)
			if (port.changes >> i & 1)
				CONTROL(port.hub, 0x23, CLEAR_FEATURE, CHANGE + i, port.port, 0);
	}
	TASK_END;
}

static int port_reset(void)
{
	static uint64_t start, first;

	TASK;
	first = now();
	if (!port.hub) {				/* here we time the reset ourselves */
		USB(HPRT0) = (USB(HPRT0) & PORT_KEEP) | PORT_DO_RESET;
		DELAY(60);
		USB(HPRT0) = USB(HPRT0) & PORT_KEEP & ~(uint32_t)PORT_DO_RESET;
		DELAY(20);
		WAIT(port_read());
		port.changes &= ENABLED;
	} else {
		CONTROL(port.hub, 0x23, SET_FEATURE, PORT_RESET, port.port, 0);
		do {
			DELAY(10);
			WAIT(port_read());
		} while (port.ok && !(port.changes & RESETTING) && !passed(first, 500));
		port.changes &= ENABLED | RESETTING;	/* a new device must stay noticed */
	}
	WAIT(port_clear());
	DELAY(10);
	WAIT(port_read());
	port.ok = port.ok && (port.status & (CONNECTED | ENABLED)) == (CONNECTED | ENABLED);
	if (!port.hub && port.ok) {			/* length of a (micro)frame in clocks of the PHY */
		uint32_t mhz = USB(GUSBCFG) & 8 ? 30 : 60;

		USB(HFIR) = (USB(HFIR) & ~0xffffu) | ((port.status & HIGH_SPEED ? 125 : 1000) * mhz - 1);
	}
	TASK_END;
}

/* ---- devices ---- */

static struct dev *child(struct dev *hub, int n)
{
	for (int i = 1; i <= MAX_DEVS; i++)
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
	if (sound.d == d) {
		sound_off();
		sound.d = NULL;
		stop_channel(CH_SOUND);
		pcm_attach(0);
	}
	if (screen.d == d) {
		dlink_detach();
		screen.d = NULL;
	}
	for (int c = 0; c < CHANNELS; c++)
		if (xfers[c].busy && xfers[c].d == d)
			stop(c);
	for (int i = 1; i <= MAX_DEVS; i++)
		if (devs[i].used && !devs[i].gone && devs[i].parent == d)
			mark_gone(&devs[i]);		/* at most 6 levels */
}

static void clean_up(void)
{
	for (int i = 1; i <= MAX_DEVS; i++)
		if (devs[i].gone)
			devs[i].used = devs[i].gone = 0;
}

/* find the hub, keyboard, mouse and display interfaces in the configuration in buf */
static void parse_configuration(struct dev *d, int len)
{
	int kind = 0, interface = 0, n = 0;

	for (int i = 0; i + 2 <= len && buf[i] >= 2 && i + buf[i] <= len; i += buf[i]) {
		const uint8_t *p = buf + i;

		if (p[1] == 4 && p[0] >= 9) {		/* interface; not its other settings */
			interface = p[2];
			kind = p[3] ? 0 : p[5] == 9 ? KIND_HUB :
			       p[5] == 0xff && !p[6] && !p[7] && d->vendor == 0x17e9 && d->speed == HIGH ? KIND_DISPLAY :
			       p[5] != 3 || p[6] != 1 ? 0 : p[7] == 1 ? HID_KEYBOARD : p[7] == 2 ? HID_MOUSE : 0;
		} else if (p[1] == 5 && p[0] >= 7 && kind && n < MAX_EP) {
			int size = (p[4] | p[5] << 8) & 0x7ff, want = kind == KIND_DISPLAY ? 0x02 : 0x83, ms;

			if (((p[2] & 0x80) | (p[3] & 3)) != want || !(p[2] & 15) || !size)
				continue;
			if (kind != KIND_DISPLAY && size > REPORT)
				continue;
			/* a fast device gives the exponent of a number of microframes */
			ms = d->speed != HIGH ? p[6] : p[6] > 12 ? 256 : p[6] > 3 ? 1 << (p[6] - 4) : 1;
			/* sooner than it asks: we do not come here exactly in time */
			ms = kind == KIND_HUB ? 100 : ms > 10 ? 8 : ms > 5 ? ms * 3 / 4 : 4;
			d->ep[n++] = (struct ep){ .kind = kind, .interface = interface, .address = p[2], .size = size,
						  .ms = ms, .hid = -1 };
			kind = 0;
		}
	}
}

/* set up the device at port.hub, port.port: new_dev is the device, or NULL if it does not work */
static struct dev *new_dev;

static struct dev *add_dev(void)
{
	struct dev *hub = port.hub, *d = NULL;

	for (int i = MAX_DEVS; i; i--)
		if (!devs[i].used)
			d = &devs[i];
	if (!d)
		return NULL;
	memset(d, 0, sizeof(*d));
	d->used = 1;
	d->parent = hub;
	d->port = port.port;
	d->speed = port.status & LOW_SPEED ? LOW : port.status & HIGH_SPEED ? HIGH : FULL;
	d->packet0 = d->speed == HIGH ? 64 : 8;
	if (hub) {
		d->level = hub->level + 1;
		if (d->speed != HIGH) {			/* the nearest high speed hub translates */
			d->tt_hub = hub->speed == HIGH ? hub - devs : hub->tt_hub;
			d->tt_port = hub->speed == HIGH ? port.port : hub->tt_port;
		}
	}
	return d;
}

static int set_up(void)
{
	/* the "standard channel" of a DisplayLink adapter: without this key it ignores what we send */
	static const uint8_t key[16] = { 0x57, 0xcd, 0xdc, 0xa7, 0x1c, 0x88, 0x5e, 0x15,
					 0x60, 0xfe, 0xc6, 0x97, 0x16, 0x3d, 0x47, 0xf2 };
	static struct dev *d;
	static int try, i, configuration, has_sound;
	static uint32_t pixels;
	static uint64_t start;

	TASK;
	new_dev = NULL;
	for (try = 0; try < 6 && !new_dev; try++) {	/* a sound card did not answer in its first 0.4 s */
		if (try)
			DELAY(200);
		WAIT(port_reset());
		if (!port.ok)
			continue;
		d = add_dev();
		if (!d)
			break;

		/* it still has address 0 */
		CONTROL_AT(d, 0, 0x80, 6, 0x100, 0, 8);
		debug("hub %d port %d: device %d, speed %d, tt %d.%d: %d\n", port.hub ? (int)(port.hub - devs) : 0,
		      port.port, (int)(d - devs), d->speed, d->tt_hub, d->tt_port, ctl.result);
		if (ctl.result != OK || ctl.len < 8)
			goto failed;
		if (d->speed == FULL) {
			if (buf[7] != 8 && buf[7] != 16 && buf[7] != 32 && buf[7] != 64)
				goto failed;
			d->packet0 = buf[7];
		}
		CONTROL_AT(d, 0, 0, 5, d - devs, 0, 0);
		if (ctl.result != OK)
			goto failed;
		DELAY(10);
		CONTROL(d, 0x80, 6, 0x100, 0, 18);
		if (ctl.result != OK || ctl.len < 18)
			goto failed;
		d->vendor = buf[8] | buf[9] << 8;
		d->product = buf[10] | buf[11] << 8;

		CONTROL(d, 0x80, 6, 0x200, 0, 9);
		if (ctl.result != OK || ctl.len < 9)
			goto failed;
		i = buf[2] | buf[3] << 8;
		configuration = buf[5];
		CONTROL(d, 0x80, 6, 0x200, 0, i > (int)sizeof(buf) ? (int)sizeof(buf) : i < 9 ? 9 : i);
		if (ctl.result != OK)
			goto failed;
		parse_configuration(d, ctl.len);
		has_sound = parse_sound(d, ctl.len);
		if (!d->ep[0].kind && !has_sound) {			/* another kind of device: leave it alone */
			kprintf("USB: %04x:%04x is not a keyboard, mouse, hub, display or sound card\n", d->vendor, d->product);
			new_dev = d;
			break;
		}
		CONTROL(d, 0, 9, configuration, 0, 0);
		if (ctl.result != OK)
			goto failed;

		if (d->ep[0].kind == KIND_HUB) {
			CONTROL(d, 0xa0, 6, 0x2900, 0, 9);
			if (ctl.result != OK || ctl.len < 7 || !buf[2] || d->level > 4)
				goto failed;
			d->hub_ports = buf[2] > 31 ? 31 : buf[2];
			configuration = buf[5] * 2;	/* ms until the power is good */
			for (i = 1; i <= d->hub_ports; i++)
				CONTROL(d, 0x23, SET_FEATURE, PORT_POWER, i, 0);
			DELAY(configuration < 100 ? 100 : configuration);
			d->ports.pending = ((2u << d->hub_ports) - 1) & ~1u;
		}
		for (i = 0; i < MAX_EP && d->ep[i].kind; i++) {
			if (d->ep[i].kind == HID_KEYBOARD || d->ep[i].kind == HID_MOUSE) {
				/* boot protocol, but not for a mouse that tells what is in its reports; may be refused.
				   A mouse reports only when something changes, a keyboard also every 128 ms, in case
				   that a report was lost */
				configuration = 0;
				if (d->ep[i].kind == HID_MOUSE) {
					CONTROL(d, 0x81, 6, 0x2200, d->ep[i].interface, 255);
					configuration = hid_mouse_layout(buf, ctl.result == OK ? ctl.len : 0);
				}
				CONTROL(d, 0x21, 0x0b, configuration, d->ep[i].interface, 0);
				CONTROL(d, 0x21, 0x0a, d->ep[i].kind == HID_KEYBOARD ? 32 << 8 : 0, d->ep[i].interface, 0);
				d->ep[i].hid = hid_attach(d->ep[i].kind);
			} else if (d->ep[i].kind == KIND_DISPLAY && !screen.d) {
				pixels = 2080000;
				CONTROL(d, 0x80, 6, 0x5f00, 0, 255);
				if (ctl.result == OK && ctl.len > 5 && buf[1] == 0x5f)	/* key (2 bytes), length, value */
					for (int k = 5; k + 3 <= ctl.len && k + 3 + buf[k + 2] <= ctl.len; k += 3 + buf[k + 2])
						if (buf[k] == 0 && buf[k + 1] == 2 && buf[k + 2] >= 4)
							memcpy(&pixels, buf + k + 3, 4);
				memcpy(buf, key, 16);
				CONTROL(d, 0x40, 0x12, 0, 0, 16);
				debug("display: %u pixels, key: %d\n", pixels, ctl.result);
				if (ctl.result != OK)
					goto failed;
				screen.d = d;
				screen.e = &d->ep[i];
				screen.failed = screen.sent = 0;
				dlink_attach(pixels);
			}
		}
		if (has_sound) {
			CONTROL(d, 1, 11, sound.setting, sound.interface, 0);
			if (ctl.result != OK)
				goto failed;
			buf[0] = 44100 & 0xff, buf[1] = 44100 >> 8, buf[2] = 0;
			CONTROL(d, 0x22, 1, 0x100, sound.endpoint, 3);	/* refused if there is no choice */
			debug("sound: endpoint %x, unit %d, rate: %d\n", sound.endpoint, sound.unit, ctl.result);
			if (sound.unit) {		/* not every card has each of these */
				buf[0] = 0;
				CONTROL(d, 0x21, 1, 0x100, sound.unit << 8 | sound.control, 1);	/* not mute */
				for (i = 0; i <= 2; i++) {	/* all, left, right: 6 dB below the loudest */
					CONTROL(d, 0xa1, 0x83, 0x200 | i, sound.unit << 8 | sound.control, 2);
					if (ctl.result != OK || ctl.len != 2)
						continue;
					ctl.len = (int16_t)(buf[0] | buf[1] << 8) - 6 * 256;
					buf[0] = ctl.len, buf[1] = ctl.len >> 8;
					CONTROL(d, 0x21, 1, 0x200 | i, sound.unit << 8 | sound.control, 2);
					debug("sound: volume %d: %d\n", i, ctl.result);
				}
			}
			sound.d = d;
			pcm_attach(1);
		}
		d->configured = 1;
		new_dev = d;
		break;
failed:
		debug("set-up failed: %d, %d bytes\n", ctl.result, ctl.len);
		/* the hub may still have a part of it, which stops the next device too; not after a stall */
		if (d->tt_hub && ctl.result != OK && ctl.result != STALL) {
			CONTROL(&devs[d->tt_hub], 0x23, CLEAR_TT_BUFFER, 0, d->tt_port, 0);
			CONTROL(&devs[d->tt_hub], 0x23, CLEAR_TT_BUFFER, (int)(d - devs) << 4, d->tt_port, 0);
		}
		mark_gone(d);
		clean_up();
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
	if (changes)
		WAIT(port_clear());
	d = child(port.hub, port.port);
	if (d && (changes & CONNECTED || (port.status & (CONNECTED | ENABLED)) != (CONNECTED | ENABLED))) {
		debug("device %d is gone\n", (int)(d - devs));
		mark_gone(d);
		clean_up();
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
	TASK_END;
}

/* ---- the task that does everything ---- */

static struct { enum { NOTHING, PORT, REPAIR, LEDS, SCREEN } what; struct dev *d; struct ep *e; } work;

static int find_work(void)
{
	int n;

	work.what = NOTHING;
	for (int i = 1; i <= MAX_DEVS; i++) {
		struct dev *d = &devs[i];

		if (!d->used || d->gone || !d->configured)
			continue;
		for (int e = 0; e < MAX_EP && d->ep[e].kind; e++) {
			work.d = d;
			work.e = &d->ep[e];
			if (work.e->dead == 1)
				return work.what = REPAIR;
			if (work.e->kind == HID_KEYBOARD && !work.e->dead && work.e->leds != want_leds)
				return work.what = LEDS;
		}
	}
	for (int i = 0; i <= MAX_DEVS; i++) {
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
	if (screen.d && screen.failed && screen.e->errors < 5)
		return work.what = SCREEN;
	return 0;
}

static int main_task(void)
{
	static uint64_t start;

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
		} else if (work.what == SCREEN) {	/* an error while sending a picture: start again */
			DELAY(20);
			CONTROL(screen.d, 2, CLEAR_FEATURE, 0, screen.e->address, 0);
			if (screen.d) {
				screen.e->errors++;
				screen.e->toggle = DATA0;
				screen.failed = screen.sent = 0;
				dlink_attach(0);
			}
		} else {
			CONTROL(work.d, 2, CLEAR_FEATURE, 0, work.e->address, 0);
			work.e->toggle = DATA0;
			work.e->dead = 0;
			/* no answer at all: it may have restarted itself, for example after a dip of the 5 V.
			   Then it waits for a new address: do the same as when it is plugged in again */
			if (++work.e->errors > 3 && work.d->used && !work.d->gone) {
				debug("device %d does not answer, set up again\n", (int)(work.d - devs));
				(work.d->parent ? &work.d->parent->ports : &root)->pending |= 1u << work.d->port;
				mark_gone(work.d);
				clean_up();
				DELAY(300);
			}
		}
	}
	TASK_END;
}

/* ---- keyboards, mice and hubs: has something changed? One question at a time ---- */

static struct { struct dev *d; struct ep *e; } asked;

static void answer(void)
{
	struct xfer *x = &xfers[CH_REPORT];
	struct dev *d = asked.d;
	struct ep *e = asked.e;

	asked.d = NULL;
	if (!d->used || d->gone)
		return;
	e->toggle = x->pid;
	if (x->result == OK) {
		e->errors = 0;
		if (e->kind == KIND_HUB) {
			for (uint32_t b = 0; b < x->done && b < 4; b++)
				d->ports.pending |= (uint32_t)report[b] << 8 * b;
			d->ports.pending &= (2u << d->hub_ports) - 1;
		} else if (e->hid >= 0) {
			hid_report(e->kind, e->hid, report, x->done);
		}
	} else if (x->result != NOTHING_NEW) {
		debug("device %d: read error %d\n", (int)(d - devs), x->result);
		e->dead = 1;
	}
}

static void ask(void)
{
	uint64_t t = now();

	if (xfers[CH_REPORT].busy) {
		if (!passed(xfers[CH_REPORT].start, 50))
			return;
		stop(CH_REPORT);
		xfers[CH_REPORT].result = NOTHING_NEW;
	}
	if (asked.d)
		answer();
	for (int i = 1; i <= MAX_DEVS; i++)
		for (int n = 0; devs[i].used && !devs[i].gone && devs[i].configured && n < MAX_EP; n++) {
			struct ep *e = &devs[i].ep[n];

			if (!e->kind || e->kind == KIND_DISPLAY || e->dead || t < e->next)
				continue;
			e->next = t + e->ms * TIMER_MS;
			asked.d = &devs[i];
			asked.e = e;
			/* only complete packets, and the buffer has room for one of 64 bytes */
			begin(CH_REPORT, asked.d, i, e->address & 15, 1, INTERRUPT_EP, e->toggle, e->size, report,
			      e->size);
			return;
		}
}

/* ---- */

static void work_on(void)
{
	uint64_t start = now();

	if (!running || busy)
		return;
	busy = 1;
	hid_tick(start);
	want_leds = key_lights();
	if (USB(HPRT0) & (PORT_CONNECT_CHANGE | PORT_ENABLE_CHANGE))
		root.pending |= 1 << 1;
	step_all();
	ask();
	main_task();
	/* while a device is set up, use a little more time */
	while (xfers[CH_CONTROL].busy && !passed(start, 1)) {
		step_all();
		if (!xfers[CH_CONTROL].busy)
			main_task();
	}
	busy = 0;
}

void usb_poll(void)
{
	uint64_t on = irq_off();

	work_on();
	irq_restore(on);
}

int usb_interrupt(void)
{
	int n;

	if (!running)
		return 0;
	if (sound.on && USB(GINTSTS) & SOF) {
		USB(GINTSTS) = SOF;
		usb_sound_poll();
		if (!USB(HAINT))
			return 1;
		handled = 1;
	}
	step_all();
	if (!busy) {
		busy = 1;
		ask();				/* give the report to the keyboard or mouse now */
		main_task();
		busy = 0;
	}
	n = handled;
	handled = 0;
	return n;
}

/* ---- start ---- */

static void wait_ms(unsigned ms)
{
	for (uint64_t t = now(); !passed(t, ms);)
		;
}

static int expect(uint32_t r, uint32_t mask, uint32_t value, unsigned ms, const char *what)
{
	for (uint64_t t = now(); (USB(r) & mask) != value;)
		if (passed(t, ms)) {
			kprintf("USB: %s failed (%x = %x)\n", what, r, USB(r));
			return -1;
		}
	return 0;
}

static int core_reset(void)
{
	uint32_t version = USB(GSNPSID) & 0xffff;	/* before the reset: during it this reads as something else */

	if (expect(GRSTCTL, 1u << 31, 1u << 31, 100, "bus idle"))
		return -1;
	USB(GRSTCTL) = 1;
	if (version < 0x420a) {
		if (expect(GRSTCTL, 1, 0, 100, "reset"))
			return -1;
	} else {
		if (expect(GRSTCTL, 1u << 29, 1u << 29, 100, "reset"))
			return -1;
		USB(GRSTCTL) = (USB(GRSTCTL) & ~1u) | 1u << 29;
	}
	wait_ms(100);					/* U-Boot: else it does not stay the host */
	return 0;
}

static void board_on(void)
{
#ifdef USB_A_SWITCH
	/* GPIOA30 connects the USB-A plug (instead of USB-C), GPIOB5 is its 5 V: usb-host.sh of Milk-V */
	REG32(0x03001078) = 3;				/* pin AUX0 = XGPIOA_30 */
	REG32(0x03001100) = 3;				/* pin USB_VBUS_EN = XGPIOB_5 */
	REG32(0x03020000) |= 1u << 30;
	REG32(0x03020004) |= 1u << 30;
	REG32(0x03021000) &= ~(1u << 5);	/* off first: after a restart of the board a device can hang */
	REG32(0x03021004) |= 1u << 5;
	wait_ms(500);
	REG32(0x03021000) |= 1u << 5;
	wait_ms(500);
#endif
	REG32(0x03002004) |= 0xfu << 28;		/* clocks */
	REG32(0x03002008) |= 1;
	REG32(0x03003000) &= ~(1u << 11);		/* reset; 0 = in reset */
	wait_ms(1);
	REG32(0x03003000) |= 1u << 11;
	wait_ms(1);
	REG32(0x030000b4) |= 1u << 7;			/* a correction for the receive buffer */
	REG32(0x03000048) = (REG32(0x03000048) & ~0xc0u) | 0x42;	/* PHY: we are the host, power is there */
	mb();
	wait_ms(1);
}

static int controller_on(void)
{
	uint32_t id, total, rx, np, per, channels;

	board_on();
	id = USB(GSNPSID);
	debug("id %x, hardware %x %x %x\n", id, USB(GHWCFG2), USB(GHWCFG3), USB(GHWCFG4));
	if (id >> 16 != 0x4f54 || (USB(GHWCFG2) >> 3 & 3) != 2) {	/* "OT", and with its own DMA */
		kprintf("USB: unknown controller (%x, %x)\n", id, USB(GHWCFG2));
		return -1;
	}
	USB(GAHBCFG) = 0;
	if (core_reset())
		return -1;
	/* PHY with UTMI+, 8 or 16 bits wide, and again a reset; then host only */
	USB(GUSBCFG) = (USB(GUSBCFG) & ~(1u << 3 | 1u << 4 | 1u << 6 | 1u << 22)) |
		       (USB(GHWCFG4) >> 14 & 3 ? 1u << 3 : 0);
	if (core_reset())
		return -1;
	USB(GUSBCFG) = (USB(GUSBCFG) & ~(1u << 30 | 1u << 8 | 1u << 9)) | 1u << 29;
	wait_ms(50);
	if (expect(GINTSTS, 1, 1, 200, "host mode"))
		return -1;
	USB(PCGCTL) = 0;
	USB(HCFG) = USB(HCFG) & ~7u;

	/* divide the buffer memory (words of 32 bits): receive, send, send for interrupt endpoints. The
	   values after a reset are the largest that are possible */
	total = USB(GHWCFG3) >> 16;
	if (USB(GHWCFG2) >> 19 & 1 && total >= 512) {
		rx = USB(GRXFSIZ) & 0xffff, np = USB(GNPTXFSIZ) >> 16, per = USB(HPTXFSIZ) >> 16;
		if (rx > total * 3 / 8)
			rx = total * 3 / 8;
		if (np > total / 2)
			np = total / 2;
		if (per > total - rx - np)
			per = total - rx - np;
		USB(GRXFSIZ) = rx;
		USB(GNPTXFSIZ) = np << 16 | rx;
		USB(HPTXFSIZ) = per << 16 | (rx + np);
	}
	USB(GRSTCTL) = 0x10 << 6 | 1 << 5;		/* empty all of them */
	if (expect(GRSTCTL, 1 << 5, 0, 10, "empty TX"))
		return -1;
	USB(GRSTCTL) = 1 << 4;
	if (expect(GRSTCTL, 1 << 4, 0, 10, "empty RX"))
		return -1;
	wait_ms(1);

	channels = (USB(GHWCFG2) >> 14 & 15) + 1;
	if (channels < ALL_CHANNELS)
		return -1;
	for (uint32_t i = 0; i < channels; i++)
		if (CH(i, HCCHAR) & CH_ENABLE)
			CH(i, HCCHAR) = (CH(i, HCCHAR) & ~(1u << 15)) | CH_ENABLE | CH_DISABLE;
	wait_ms(1);
	for (uint32_t i = 0; i < channels; i++)
		CH(i, HCINTMSK) = 0, CH(i, HCINT) = 0x3fff;

	USB(HAINTMSK) = (1 << CHANNELS) - 1;
	USB(GINTSTS) = ~0u;
	USB(GINTMSK) = 1 << 25;				/* channels; the port is polled */
	USB(GAHBCFG) = 1 << 5 | 7 << 1 | 1;		/* DMA, bursts of 16, interrupts on */
	USB(HPRT0) = (USB(HPRT0) & PORT_KEEP) | PORT_POWERED;
	return 0;
}

void usb_init(void)
{
	uint64_t first, last;
	uint32_t version;
	int n = 0;

	if (controller_on())
		return;
	running = 1;
	root.pending = 1 << 1;
	irq_enable(USB_IRQ);
	first = last = now();
	/* a hub needs a moment before it shows itself */
	while (!passed(last, devs[1].used ? 500 : 1500) && !passed(first, 8000)) {
		usb_poll();
		if (!idle)
			last = now();
	}
	version = USB(GSNPSID);
	kprintf("USB: DWC2 %x.%02x%x", version >> 12 & 15, version >> 4 & 0xff, version & 15);
	for (int i = 1; i <= MAX_DEVS; i++)
		for (int e = 0; devs[i].used && !devs[i].gone && e < MAX_EP; e++) {
			int kind = devs[i].ep[e].kind;

			if (!kind || kind == KIND_HUB)
				continue;
			kprintf(", %s %04x:%04x", kind == HID_MOUSE ? "mouse" : kind == HID_KEYBOARD ? "keyboard" :
				"DisplayLink", devs[i].vendor, devs[i].product);
			n++;
		}
	if (sound.d)
		kprintf(", sound card %04x:%04x", sound.d->vendor, sound.d->product), n++;
	kprintf(n ? "\n" : ", no display, keyboard or mouse\n");
}

/* The controller must not touch the memory any more */
void usb_stop(void)
{
	uint64_t on = irq_off();

	if (running) {
		if (screen.d)
			usb_bulk_wait();
		running = 0;
		sound_off();
		stop_channel(CH_SOUND);
		USB(GAHBCFG) = 0;
		for (int c = 0; c < CHANNELS; c++)
			stop(c);
		USB(GRSTCTL) = 1;
	}
	irq_restore(on);
}
