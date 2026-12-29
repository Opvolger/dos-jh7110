// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The HDMI screen, always 32 bits per pixel and 60 Hz. 640x480 for the 80x25 text screen of bios.c and for
 * mode 13h; programs get more sizes, and true colour, with the VESA functions (VBE) at the end of this
 * file. Registers: docs/video-and-sound.md.
 */
#include "kernel.h"

#define PMU	((volatile uint32_t *)0x17030000)
#define SYSCRG	((volatile uint32_t *)0x13020000)
#define PINS	((volatile uint32_t *)0x13040000)
#define DC	((volatile uint32_t *)0x29400000)	/* display controller DC8200 */
#define HDMI	((volatile uint32_t *)0x29590000)	/* registers of 8 bits, 4 bytes apart */
#define SYSCON	((volatile uint32_t *)0x295b0000)
#define VOUTCRG	((volatile uint32_t *)0x295c0000)
#define L2FLUSH	((volatile uint64_t *)0x02010200)
#define UNCACHED 0x400000000ul				/* RAM again, not through the cache */
#define ON	(1u << 31)

enum { COLS = 80, ROWS = 25, MAX_W = 1280, MAX_H = 1024 };

/* an HDMI signal: visible, front porch, sync, back porch */
struct signal {
	uint16_t w, hfp, hsync, hbp, h, vfp, vsync, vbp;
	uint8_t positive;			/* both syncs */
	uint8_t pre_pll[9];			/* registers 1A1-1A6 and 1D1-1D3 */
	uint8_t post_pll[3];			/* 1AB-1AD */
	uint32_t khz;
};
static const struct signal signals[] = {
	{ 640, 16, 96, 48, 480, 10, 2, 33, 0, { 0x01, 0x40, 0x64, 0x2f, 0x6c, 0x64, 0xcc, 0xcc, 0xcd }, { 1, 0x50, 0x0d }, 25200 },
	{ 800, 40, 128, 88, 600, 1, 4, 23, 1, { 0x01, 0x70, 0x50, 0x2a, 0x4c, 0x42 }, { 1, 0x14, 0x01 }, 40000 },
	{ 1024, 24, 136, 160, 768, 3, 6, 29, 0, { 0x01, 0x70, 0x82, 0x2a, 0x0c, 0x42 }, { 1, 0x14, 0x01 }, 65000 },
	{ 1280, 110, 40, 220, 720, 5, 5, 20, 1, { 0x01, 0x70, 0x63, 0x1a, 0x41, 0x64 }, { 1, 0x14, 0x01 }, 74250 },
	{ 1280, 48, 112, 248, 1024, 1, 3, 38, 1, { 0x01, 0x70, 0x5a, 0x30, 0x05, 0x42 }, { 1, 0x14, 0x01 }, 108000 },
};
static const struct signal *hdmi = &signals[0];	/* now on the cable */

/* graphics modes: the numbers of VGA and VESA; 150h and up are our own */
struct mode { uint16_t nr, w, h, bits; };
static const struct mode modes[] = {
	{ 0x13, 320, 200, 8 }, { 0x150, 320, 240, 8 }, { 0x100, 640, 400, 8 }, { 0x101, 640, 480, 8 },
	{ 0x103, 800, 600, 8 }, { 0x105, 1024, 768, 8 }, { 0x151, 1280, 720, 8 }, { 0x107, 1280, 1024, 8 },
	{ 0x112, 640, 480, 32 }, { 0x115, 800, 600, 32 }, { 0x118, 1024, 768, 32 }, { 0x152, 1280, 720, 32 },
	{ 0x11b, 1280, 1024, 32 },
};
enum { MODES = sizeof(modes) / sizeof(*modes) };
static const struct mode *volatile mode;	/* NULL: text */
static int by_itself;				/* the clock interrupt shows the picture: the program does not */
static int dac8;				/* palette values have 8 bits instead of 6 */

static uint32_t memory[MAX_H * MAX_W] __attribute__((aligned(4096)));
static uint64_t *fb;			/* the same, uncached, two pixels at a time; NULL: no screen */
static uint32_t on_screen[ROWS * COLS];	/* the cells that are visible now; bit 16 = cursor */
static uint8_t picture[MAX_W * MAX_H] __attribute__((aligned(4096)));
static uint32_t palette[256];

static void delay_ms(int ms)
{
	for (uint64_t t = csr_read(time); csr_read(time) - t < ms * 4000ul;)
		;
}

static int wait_bits(volatile uint32_t *reg, uint32_t bits)
{
	for (uint64_t t = csr_read(time); csr_read(time) - t < 400000;)
		if ((*reg & bits) == bits)
			return 0;
	return -1;
}

static uint32_t rgb(int r, int g, int b)	/* 6 bits each, as in the VGA palette */
{
	return (r & 63) * 255 / 63 << 16 | (g & 63) * 255 / 63 << 8 | (b & 63) * 255 / 63;
}

static const uint32_t colors[16] = {
	0x000000, 0x0000aa, 0x00aa00, 0x00aaaa, 0xaa0000, 0xaa00aa, 0xaa5500, 0xaaaaaa,
	0x555555, 0x5555ff, 0x55ff55, 0x55ffff, 0xff5555, 0xff55ff, 0xffff55, 0xffffff,
};

/* the palette that a VGA card starts with */
static void default_palette(void)
{
	static const uint8_t gray[16] = { 0, 5, 8, 11, 14, 17, 20, 24, 28, 32, 36, 40, 45, 50, 56, 63 };
	static const uint8_t high[3] = { 63, 28, 16 }, low[3][3] = { { 0, 31, 45 }, { 0, 14, 20 }, { 0, 8, 11 } };
	int n = 32;

	memset(palette, 0, sizeof(palette));
	for (int i = 0; i < 16; i++) {
		palette[i] = colors[i];
		palette[16 + i] = rgb(gray[i], gray[i], gray[i]);
	}
	for (int v = 0; v < 3; v++)
		for (int s = 0; s < 3; s++)
			for (int hue = 0; hue < 24; hue++) {
				int lo = low[v][s], hi = high[v], step = (hi - lo) * (hue & 3) / 4;
				int up = lo + step, down = hi - step, r, g, b;

				switch (hue / 4) {
				case 0: r = up, g = lo, b = hi; break;
				case 1: r = hi, g = lo, b = down; break;
				case 2: r = hi, g = up, b = lo; break;
				case 3: r = down, g = hi, b = lo; break;
				case 4: r = lo, g = hi, b = up; break;
				default: r = lo, g = down, b = hi; break;
				}
				palette[n++] = rgb(r, g, b);
			}
}

static int set_signal(const struct signal *m);

static int start(void)
{
	/* power, clocks and resets; without them the CPU hangs at the first access */
	if (!(PMU[0x80 / 4] & 0x10)) {
		PMU[0x0c / 4] = 0x10;
		PMU[0x44 / 4] = 0xff;
		PMU[0x44 / 4] = 0x05;
		PMU[0x44 / 4] = 0x50;
		if (wait_bits(&PMU[0x80 / 4], 0x10))
			return -1;
		delay_ms(50);
	}
	SYSCRG[0xf0 / 4] |= ON;
	SYSCRG[0x2f8 / 4] &= ~(1u << 26);
	if (wait_bits(&SYSCRG[0x308 / 4], 1u << 26))
		return -1;
	SYSCRG[0xe8 / 4] |= ON;
	SYSCRG[0xf8 / 4] |= ON;
	SYSCRG[0xf4 / 4] |= ON;
	SYSCRG[0xfc / 4] |= ON;
	SYSCRG[0x2fc / 4] &= ~(1u << 11);
	if (wait_bits(&SYSCRG[0x30c / 4], 1u << 11))
		return -1;
	for (int i = 4; i <= 6; i++)
		VOUTCRG[i] |= ON;
	for (int i = 15; i <= 17; i++)
		VOUTCRG[i] |= ON;
	VOUTCRG[0x48 / 4] &= ~0x207u;
	if (wait_bits(&VOUTCRG[0x4c / 4], 0x207) || DC[0x20 / 4] != 0x8200)
		return -1;

	/* GPIO15 is the "a screen is connected" signal */
	PINS[0x15c / 4] |= 1;
	PINS[0x0c / 4] = (PINS[0x0c / 4] & 0x00ffffff) | 1u << 24;
	PINS[0x88 / 4] = (PINS[0x88 / 4] & ~0xffu) | 17;

	SYSCON[1] = (SYSCON[1] & ~(0x3fu << 25)) | 0x0c000000;
	SYSCON[2] &= ~(1u << 4);

	HDMI[0] |= 1 << 5;
	delay_ms(1);
	HDMI[0] |= 1 << 6;
	delay_ms(1);
	HDMI[0] = (HDMI[0] & ~4u) | 0x11;
	HDMI[0x52] = 0;				/* DVI: a picture only; sound.c changes it */
	return set_signal(&signals[0]);
}

static int set_signal(const struct signal *m)
{
	static const uint16_t pre[] = { 0x1a1, 0x1a2, 0x1a3, 0x1a4, 0x1a5, 0x1a6, 0x1d1, 0x1d2, 0x1d3 };
	const unsigned htotal = m->w + m->hfp + m->hsync + m->hbp, vtotal = m->h + m->vfp + m->vsync + m->vbp;
	const unsigned hstart = m->w + m->hfp, vstart = m->h + m->vfp;
	const uint32_t sync = m->positive ? 1u << 30 : 3u << 30;
	const uint32_t dc[][2] = {
		{ 0x1430, htotal << 16 | m->w }, { 0x1438, sync | (hstart + m->hsync) << 15 | hstart },
		{ 0x1440, vtotal << 16 | m->h }, { 0x1448, sync | (vstart + m->vsync) << 15 | vstart },
		{ 0x1518, 5 << 26 }, { 0x1400, (uint64_t)memory }, { 0x1408, m->w * 4 },	/* X8R8G8B8, bytes per line */
		{ 0x24d8, 0 }, { 0x24e0, m->h << 15 | m->w }, { 0x1810, m->h << 15 | m->w }, { 0x2510, 2 },
		{ 0x1cc0, 0x3000 }, { 0x1cd0, 0 }, { 0x14b8, 5 }, { 0x1418, 0x1111 },
		{ 0x1ccc, 1 }, { 0x2518, 1 },
	};
	const uint16_t timing[] = { htotal, htotal - m->w, m->hsync + m->hbp, m->hsync, vtotal };

	hdmi = m;
	HDMI[0x05] = 3;				/* no picture and sound for now */
	DC[0x1ccc / 4] = 0;			/* stop: it does not take a new size while it runs */
	DC[0x2518 / 4] = 1;
	delay_ms(20);
	HDMI[0] |= 2;				/* off while we change it */
	HDMI[0xe2] = HDMI[0xe3] = HDMI[0xe1] = 0;
	HDMI[0xe0] = 0x15;
	HDMI[0x1b0] |= 4;
	HDMI[0x1cc] = 0x0f;
	HDMI[0x1a0] = (HDMI[0x1a0] & ~2u) | 1;
	for (unsigned i = 0; i < sizeof(pre) / 2; i++)
		HDMI[pre[i]] = m->pre_pll[i];
	HDMI[0x1a0] &= ~1u;
	if (wait_bits(&HDMI[0x1a9], 1))
		return -1;
	for (int i = 0; i < 3; i++)
		HDMI[0x1ab + i] = m->post_pll[i];
	HDMI[0x1aa] = 0x0e;
	if (wait_bits(&HDMI[0x1af], 1))
		return -1;
	HDMI[0x1b4] = 0x07;
	HDMI[0x1be] = 0x71;
	HDMI[0x1b2] = 0x8f;
	delay_ms(50);
	HDMI[0xce] = 0;
	HDMI[0xce] = 1;
	VOUTCRG[0x1c / 4] = VOUTCRG[0x20 / 4] = ON | 1u << 24;	/* pixel clock from this PLL */

	for (unsigned i = 0; i < sizeof(dc) / 8; i++)
		DC[dc[i][0] / 4] = dc[i][1];

	HDMI[0x08] = m->positive ? 0x0d : 0x01;
	for (unsigned i = 0; i < 5; i++)
		HDMI[0x09 + 2 * i] = timing[i] & 0xff, HDMI[0x0a + 2 * i] = timing[i] >> 8;
	HDMI[0x13] = vtotal - m->h;
	HDMI[0x14] = m->vsync + m->vbp;
	HDMI[0x15] = m->vsync;
	HDMI[0xed] = 0x1e;
	HDMI[0xe7] = 0x2c;
	HDMI[0xe8] = 0x01;
	HDMI[0x01] = 0x01;
	HDMI[0x02] = 0x30;
	HDMI[0x04] = 0x18;
	HDMI[0x03] = (HDMI[0x03] & ~0x80u) | 1;
	HDMI[0xc9] = 0x10;
	HDMI[0x05] = 0;
	HDMI[0] &= ~2u;
	return 0;
}

static void clear(void)
{
	for (int i = 0; i < hdmi->w * hdmi->h / 2; i++)
		fb[i] = 0;
	memset(on_screen, 0xff, sizeof(on_screen));
}

void video_init(void)
{
	default_palette();
	/* the zeros of .bss may still be in the cache; they must not arrive over the picture later */
	asm volatile("fence iorw, iorw");
	for (uint64_t p = (uint64_t)memory; p < (uint64_t)memory + sizeof(memory); p += 64)
		*L2FLUSH = p;
	asm volatile("fence iorw, iorw");
	fb = (void *)((uint64_t)memory + UNCACHED);
	clear();
	if (start()) {
		fb = NULL;
		kprintf("HDMI: does not start\n");
		return;
	}
	kprintf("HDMI: 640x480, %s\n", HDMI[0xc8] & 0x80 ? "screen connected" : "no screen connected");
}

static void draw_cell(int y, int x, uint32_t c)
{
	uint64_t fg = colors[c >> 8 & 15], bg = colors[c >> 12 & 15];
	uint64_t pair[4] = { bg << 32 | bg, fg << 32 | bg, bg << 32 | fg, fg << 32 | fg };
	const uint8_t *g = font[c & 0xff];

	for (int i = 0; i < 16; i++) {
		uint64_t *p = fb + (40 + 16 * y + i) * (640 / 2) + 4 * x;
		int bits = c >> 16 && i >= 13 && i <= 14 ? 0xff : g[i];

		p[0] = pair[bits >> 6];
		p[1] = pair[bits >> 4 & 3];
		p[2] = pair[bits >> 2 & 3];
		p[3] = pair[bits & 3];
	}
}

/* show the text that changed; cursor, mouse: number of the cell, or -1 */
void video_text(const uint16_t *cells, int cursor, int mouse)
{
	if (!fb || mode)
		return;
	for (int i = 0; i < ROWS * COLS; i++) {
		uint32_t c = cells[i] | (i == cursor ? 1u << 16 : 0);

		if (i == mouse)
			c ^= 0x7700;

		if (c != on_screen[i]) {
			on_screen[i] = c;
			draw_cell(i / COLS, i % COLS, c);
		}
	}
}

/* the smallest signal that the picture fits in */
static int change_signal(int w, int h)
{
	const struct signal *m = signals;

	while (m->w < w || m->h < h)
		m++;
	if (!fb || m == hdmi)
		return 1;
	if (set_signal(m)) {
		set_signal(&signals[0]);
		m = NULL;
	}
	sound_clock(hdmi->khz, hdmi->h);
	return m != NULL;
}

/* 3 = text; returns 0 if this mode is not there */
int video_mode(int nr, int keep)
{
	const struct mode *new = NULL;
	int ok;

	for (int i = 0; i < MODES; i++)
		if (modes[i].nr == nr)
			new = &modes[i];
	if (!new && nr != 3)
		return 0;
	if (!new && !mode)
		return 1;
	if (new == mode && keep)
		return 1;
	mode = NULL;
	ok = change_signal(new ? new->w : 640, new ? new->h : 480);
	if (!ok)
		new = NULL;
	if (fb)
		clear();
	memset(picture, 0, sizeof(picture));
	default_palette();
	dac8 = 0;
	by_itself = 1;
	mode = new;
	return ok;
}

/* start of the time that the screen is not drawn */
static void wait_blank(void)
{
	uint64_t t = csr_read(time);

	DC[0x14 / 4] = 1;
	(void)DC[0x10 / 4];			/* reading clears it */
	while (!(DC[0x10 / 4] & 1) && csr_read(time) - t < 100000)
		;
}

static void show_picture(int wait)
{
	const struct mode *m = mode;
	uint64_t *line;

	if (!fb || !m)
		return;
	if (wait)
		wait_blank();
	if (m->bits == 32)			/* the program draws on the screen itself */
		return;
	line = fb + (hdmi->h - (m->w == 320 ? 2 : 1) * m->h) / 2 * (hdmi->w / 2);
	for (int y = 0; y < m->h; y++) {
		const uint8_t *s = picture + y * m->w;

		if (m->w == 320) {		/* twice the size */
			for (int x = 0; x < 320; x++) {
				uint64_t c = palette[s[x]];

				line[x] = line[x + 320] = c << 32 | c;
			}
			line += 640;
		} else {
			for (int x = 0; x < m->w / 2; x++)
				line[x] = (uint64_t)palette[s[2 * x + 1]] << 32 | palette[s[2 * x]];
			line += hdmi->w / 2;
		}
	}
}

/* from the clock interrupt: for programs that only write in the picture, as on a PC */
void video_tick(void)
{
	if (by_itself)
		show_picture(0);
}

static void *picture_address(const struct mode *m)
{
	return m->bits == 32 && fb ? (void *)fb : picture;
}

/* VBE 2.0, the VESA functions. Pointers are flat. AL = 4F: the function is there, AH = 0: it worked */
struct vbe_info {
	uint32_t signature;
	uint16_t version;
	uint32_t oem, capabilities, modes;
	uint16_t memory;			/* in 64 KB */
	uint16_t oem_version;
	uint32_t vendor, product, revision;
} __attribute__((packed));
struct vbe_mode {
	uint16_t attributes;
	uint8_t windows[14];			/* parts at A000h: not there */
	uint16_t pitch, w, h;
	uint8_t char_w, char_h, planes, bits, banks, model, bank_size, pages, one;
	uint8_t colour[9];			/* size and position of red, green, blue, unused */
	uint32_t address, reserved1;
	uint16_t reserved2, pitch2;
	uint8_t reserved3[10];
	uint32_t max_clock;
	uint8_t reserved4[6];
	uint64_t address64;			/* ours: the screen is above 4 GB */
} __attribute__((packed));
_Static_assert(sizeof(struct vbe_mode) == 80 && sizeof(struct vbe_info) == 34, "layout of VBE");

static int vbe(struct frame *f)
{
	static const char name[] = "RISC-V DOS, JH7110 HDMI";
	static uint16_t list[MODES];		/* without 13h, with FFFFh at the end */
	unsigned bl = f->a1 & 0xff, nr = f->a1 & 0x1ff, count = f->a2 & 0xffff, first = f->a3 & 0xffff;
	uint8_t *p = (uint8_t *)f->a5;

	switch (f->a0 & 0xff) {
	case 0x00: {				/* about the card; to DI, 512 bytes */
		struct vbe_info i = { 0x41534556, 0x200, (uint64_t)name, 1, (uint64_t)list, sizeof(memory) >> 16, 1,
				      (uint64_t)name, (uint64_t)name, (uint64_t)name };

		for (int m = 1; m < MODES; m++)
			list[m - 1] = modes[m].nr;
		list[MODES - 1] = 0xffff;
		memset(p, 0, 512);
		memcpy(p, &i, sizeof(i));
		return 1;
	}
	case 0x01:				/* about mode CX; to DI, 256 bytes */
		for (const struct mode *m = modes + 1; m < modes + MODES; m++) {
			int deep = m->bits == 32;
			uint64_t a = (uint64_t)picture_address(m);
			struct vbe_mode i = {
				.attributes = 0xfb, .pitch = m->w * m->bits / 8, .w = m->w, .h = m->h,
				.char_w = 8, .char_h = 16, .planes = 1, .bits = m->bits, .banks = 1,
				.model = deep ? 6 : 4, .one = 1, .address = a >> 32 ? 0 : a, .address64 = a,
				.pitch2 = m->w * m->bits / 8, .max_clock = 108000000,
			};

			if (m->nr != (count & 0x1ff))
				continue;
			if (deep)
				memcpy(i.colour, "\10\20\10\10\10\0\10\30", 9);
			memset(p, 0, 256);
			memcpy(p, &i, sizeof(i));
			return 1;
		}
		return 0;
	case 0x02:				/* set mode BX; bit 15: do not clear, bit 14: always so */
		if (nr >= 0x100)
			return video_mode(nr, f->a1 >> 15 & 1);
		if (nr != 0x03 && nr != 0x13)
			return 0;
		f->a0 = nr | (f->a1 >> 8 & 0x80);
		int10(f);
		return 1;
	case 0x03:
		f->a1 = mode ? mode->nr : 3;
		return 1;
	case 0x06:				/* length of a line: only the normal one */
		if (!mode)
			return 0;
		f->a1 = mode->w * mode->bits / 8, f->a2 = mode->w, f->a3 = mode->h;
		return 1;
	case 0x07:				/* first pixel on the screen: only 0,0. Shows the picture */
		if (!mode || (bl & 0x7f) > 1)
			return 0;
		if (bl == 1) {
			f->a1 = f->a2 = f->a3 = 0;
			return 1;
		}
		if (count || first)
			return 0;
		by_itself = 0;
		show_picture(1);
		return 1;
	case 0x08:				/* bits per colour of the palette, in BH */
		if (!mode || mode->bits != 8 || bl > 1)
			return 0;
		if (bl == 0)
			dac8 = (f->a1 >> 8 & 0xff) >= 8;
		f->a1 = (dac8 ? 8 : 6) << 8 | bl;
		return 1;
	case 0x09:				/* palette: CX colours from DX, 4 bytes B G R 0 at DI */
		if (!mode || mode->bits != 8 || first + count > 256 || ((bl & 0x7f) != 0 && bl != 1))
			return 0;
		if (bl == 0x80)
			wait_blank();
		for (; count; count--, first++, p += 4)
			if (bl == 1) {
				for (int i = 0; i < 3; i++)
					p[i] = (palette[first] >> 8 * i & 0xff) >> (dac8 ? 0 : 2);
				p[3] = 0;
			} else {
				palette[first] = dac8 ? (uint32_t)p[2] << 16 | p[1] << 8 | p[0] : rgb(p[2], p[1], p[0]);
			}
		return 1;
	}
	f->a0 = 0;				/* not there */
	return -1;
}

/* the functions of INT 10h for graphics; returns 0 if it is not one of them */
int video_int10(struct frame *f)
{
	unsigned first = f->a1 & 0xff, count = f->a2 & 0xffff;
	uint8_t *p = (uint8_t *)f->a3;

	switch (f->a0 >> 8 & 0xff) {
	case 0x0c:
	case 0x0d: {				/* write or read a pixel */
		unsigned x = f->a2 & 0xffff, y = f->a3 & 0xffff;

		if (!mode || mode->bits != 8 || x >= mode->w || y >= mode->h)
			return 1;
		if ((f->a0 >> 8 & 0xff) == 0x0c)
			picture[y * mode->w + x] = f->a0;
		else
			f->a0 = (f->a0 & 0xff00) | picture[y * mode->w + x];
		return 1;
	}
	case 0x10:
		switch (f->a0 & 0xff) {
		case 0x10:			/* one colour: DH, CH, CL */
			palette[first] = rgb(f->a3 >> 8, f->a2 >> 8, f->a2);
			break;
		case 0x12:			/* CX colours at DX */
			for (; count && first < 256; count--, p += 3)
				palette[first++] = rgb(p[0], p[1], p[2]);
			break;
		case 0x15:
			f->a3 = (palette[first] >> 18 & 63) << 8;
			f->a2 = (palette[first] >> 10 & 63) << 8 | (palette[first] >> 2 & 63);
			break;
		case 0x17:
			for (; count && first < 256; count--, first++) {
				*p++ = palette[first] >> 18 & 63;
				*p++ = palette[first] >> 10 & 63;
				*p++ = palette[first] >> 2 & 63;
			}
			break;
		}
		return 1;
	case 0xf0:				/* new: where is the picture? */
		f->a0 = (uint64_t)(mode ? picture_address(mode) : picture);
		return 1;
	case 0xf1:				/* new: show it; AL=1: at the vertical blank */
		by_itself = 0;
		show_picture(f->a0 & 1);
		return 1;
	case 0x4f: {
		int ok = vbe(f);

		if (ok >= 0)
			f->a0 = ok ? 0x004f : 0x014f;
		return 1;
	}
	}
	return 0;
}

int video_graphics(void) { return mode ? mode->nr : 0; }
int video_works(void) { return fb != NULL; }
