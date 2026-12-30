// SPDX-License-Identifier: GPL-2.0-only
/*
 * The screen of the Milk-V Duo S: an old DisplayLink adapter (USB 2.0, the "udl" driver of Linux). It has
 * its own memory with the picture, 16 bits per pixel. We keep the picture in RAM with 32 bits per pixel and
 * send what changed, compressed. See docs/milkv-duo-s.md.
 *
 * The commands, and the registers for the size of the picture, follow Linux 7.3, drivers/gpu/drm/udl
 * (GPL-2.0; Copyright (C) 2009 Roberto De Ioris, Jaya Kumar, Bernie Thompson; (C) 2012 Red Hat).
 */
#include "sg2000.h"
#include "usb.h"

enum { MAX_W = 1280, MAX_H = 1024, BUF = 65536, MAX_COMMAND = 640 };

/* visible, front porch, sync, back porch */
struct signal { uint16_t w, hfp, hsync, hbp, h, vfp, vsync, vbp; uint32_t khz; };
static const struct signal signals[] = {
	{ 640, 16, 96, 48, 480, 10, 2, 33, 25200 },
	{ 800, 40, 128, 88, 600, 1, 4, 23, 40000 },
	{ 1024, 24, 136, 160, 768, 3, 6, 29, 65000 },
	{ 1280, 110, 40, 220, 720, 5, 5, 20, 74250 },
	{ 1280, 48, 112, 248, 1024, 1, 3, 38, 108000 },
};
static const struct signal *now = &signals[0];

typedef uint32_t __attribute__((may_alias)) pixel;	/* also read and written two at a time */
static pixel memory[MAX_W * MAX_H] __attribute__((aligned(LINE)));	/* programs draw here */
static pixel sent[MAX_W * MAX_H] __attribute__((aligned(LINE)));	/* what the display has */
struct display display = { (uint64_t *)memory, 640, 480 };
const char display_name[] = "RISC-V DOS, DisplayLink USB";

static uint8_t bufs[2][BUF] __attribute__((aligned(LINE)));	/* one is filled while the other is sent */
static int which, used, attached;
static uint32_t max_pixels;

static void flush(void)
{
	if (!used)
		return;
	if (usb_bulk_wait()) {		/* an error: dwc2.c sets the display up again */
		attached = 0;
		used = 0;
		return;
	}
	usb_bulk_start(bufs[which], used);
	which ^= 1;
	used = 0;
}

static void reg(int nr, int value)
{
	uint8_t *p = bufs[which] + used;

	p[0] = 0xaf, p[1] = 0x20, p[2] = nr, p[3] = value;
	used += 4;
}

static void reg16(int nr, int value)
{
	reg(nr, value >> 8);
	reg(nr + 1, value & 0xff);
}

/* its counters are shift registers with feedback; this is the value after n steps */
static void reg_count(int nr, int n)
{
	uint32_t v = 0xffff;

	while (n--)
		v = (v << 1 | ((v >> 15 ^ v >> 4 ^ v >> 2 ^ v >> 1) & 1)) & 0xffff;
	reg16(nr, v);
}

static void set_signal(const struct signal *m)
{
	const int hstart = m->hsync + m->hbp, vstart = m->vsync + m->vbp;
	const uint32_t base8 = 2u * m->w * m->h;		/* the part for 24 bits per pixel, not used */
	static const uint8_t copy[] = { 0xaf, 0x6a, 0, 0, 0, 1, 0, 0, 0, 0xaf };

	reg(0xff, 0);			/* changes wait until FFh is written */
	reg(0x00, 0);			/* 16 bits per pixel */
	for (int i = 0; i < 3; i++) {
		reg(0x20 + i, 0);
		reg(0x26 + i, base8 >> (16 - 8 * i) & 0xff);
	}
	reg_count(0x01, hstart);
	reg_count(0x03, hstart + m->w);
	reg_count(0x05, vstart);
	reg_count(0x07, vstart + m->h);
	reg_count(0x09, m->w + m->hfp + hstart - 1);
	reg_count(0x0b, 1);
	reg_count(0x0d, m->hsync + 1);
	reg16(0x0f, m->w);
	reg_count(0x11, m->h + m->vfp + vstart);
	reg_count(0x13, 0);
	reg_count(0x15, m->vsync);
	reg16(0x17, m->h);
	reg(0x1b, m->khz / 5 & 0xff);
	reg(0x1c, m->khz / 5 >> 8);
	reg(0x1f, 0);			/* picture on */
	reg(0xff, 0xff);
	memcpy(bufs[which] + used, copy, sizeof(copy));		/* Linux: needed after a new size */
	used += sizeof(copy);
	flush();
}

/* pixels x to end of a line, in commands of at most 256 pixels: some pixels, then how often the last one
   is repeated, and so on */
static void send_pixels(const pixel *line, uint32_t start, int x, int end)
{
	while (x < end) {
		int stop = end - x > 256 ? x + 256 : end;
		uint32_t addr = (start + x) * 2;
		uint8_t *p, *count;

		if (used > BUF - MAX_COMMAND)
			flush();
		p = bufs[which] + used;
		p[0] = 0xaf, p[1] = 0x6b, p[2] = addr >> 16, p[3] = addr >> 8, p[4] = addr, p[5] = stop - x;
		p += 6;
		while (x < stop) {
			int n = 0, more = 0;

			count = p++;
			while (x < stop && !more) {
				uint32_t c = line[x] & 0xf8fcf8;

				p[0] = (c >> 16) | (c >> 13 & 7);
				p[1] = (c >> 5 & 0xe0) | (c >> 3 & 0x1f);
				p += 2, n++, x++;
				while (x + more < stop && (line[x + more] & 0xf8fcf8) == c)
					more++;
				if (more < 3 && x + more < stop)	/* cheaper without repeating */
					more = 0;
			}
			*count = n;
			if (more) {
				*p++ = more;
				x += more;
			}
		}
		used = p - bufs[which];
	}
}

void display_update(int y, int lines)
{
	uint64_t on = irq_off();
	const int w = display.w;

	for (; lines-- && attached; y++) {
		pixel *new = memory + y * w, *old = sent + y * w;
		uint64_t *a = (uint64_t *)new, *b = (uint64_t *)old;
		const int n = w / 2;				/* pairs of pixels */

		usb_sound_poll();
		for (int i = 0; i < n; ) {
			int first = i, last = i;

			if (a[i] == b[i]) {
				i++;
				continue;
			}
			for (; i < n && i - last < 8; i++)	/* go over small parts that did not change */
				if (a[i] != b[i]) {
					last = i;
					b[i] = a[i];
				}
			send_pixels(old, y * w, 2 * first, 2 * last + 2);
		}
	}
	if (attached && used) {
		bufs[which][used++] = 0xaf;
		flush();
	}
	irq_restore(on);
}

/* the display may have anything in its memory */
static void send_all(void)
{
	for (int i = 0; i < display.w * display.h; i++) {
		if (!(i & 1023))
			usb_sound_poll();
		sent[i] = ~memory[i];
	}
	display_update(0, display.h);
}

int display_size(int w, int h)
{
	const struct signal *m = signals;
	uint64_t on = irq_off();
	int ok;

	while (m->w < w || m->h < h)
		m++;
	ok = !attached || (uint32_t)m->w * m->h <= max_pixels;
	if (!ok)
		m = &signals[0];
	if (m != now) {
		now = m;
		display.w = m->w, display.h = m->h;
		if (attached) {
			memset(memory, 0, 4ul * m->w * m->h);
			send_all();		/* first the picture, so that there is nothing strange to see */
			set_signal(m);
		}
	}
	irq_restore(on);
	return ok;
}

/* There is no signal from the display; just keep the pace of 60 pictures per second */
void display_wait_blank(void)
{
	static uint64_t next;
	const uint64_t frame = TIMER_HZ / 60;

	if (csr_read(time) - next > frame && csr_read(time) > next)	/* too late: start again from here */
		next = csr_read(time);
	while (csr_read(time) < next) {		/* interrupts can be off here */
		uart_interrupt();
		usb_poll();
	}
	next += frame;
}

/* usb_init looks for the display, later in the start; what was drawn before that is sent then */
void display_init(void) { }

void dlink_attach(uint32_t pixels)
{
	if (pixels)			/* 0: the same display as before */
		max_pixels = pixels;
	attached = 1;
	used = 0;
	if ((uint32_t)now->w * now->h > max_pixels)	/* another display than before */
		return;
	set_signal(now);
	send_all();
}

void dlink_detach(void) { attached = 0; }
