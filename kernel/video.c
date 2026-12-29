// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The HDMI screen: one mode, 640x480 at 60 Hz, 32 bits per pixel. It shows the 80x25 text screen
 * of bios.c, or a 320x200 picture with 256 colours (mode 13h), each with twice the size.
 * The registers are explained in docs/video-and-sound.md.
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

enum { W = 640, H = 480, TOP = 40, COLS = 80, ROWS = 25, GW = 320, GH = 200 };

static uint32_t memory[H][W] __attribute__((aligned(4096)));
static uint64_t (*fb)[W / 2];		/* the same, uncached, two pixels at a time; NULL: no screen */
static uint32_t on_screen[ROWS * COLS];	/* the cells that are visible now; bit 16 = cursor */
static uint8_t picture[GW * GH] __attribute__((aligned(4096)));
static uint32_t palette[256];
static int graphics;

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

static int start(void)
{
	static const uint8_t pll[][2] = {	/* 25.2 MHz from 24 MHz; the index is 0x100 + first */
		{ 0xa1, 0x01 }, { 0xa2, 0x40 }, { 0xa3, 0x64 }, { 0xa4, 0x2f }, { 0xa5, 0x6c },
		{ 0xa6, 0x64 }, { 0xd1, 0xcc }, { 0xd2, 0xcc }, { 0xd3, 0xcd },
	};
	static const uint8_t timing[] = {	/* from register 8 */
		0x01, 0x20, 0x03, 0xa0, 0x00, 0x90, 0x00, 0x60, 0x00, 0x0d, 0x02, 0x2d, 0x23, 0x02,
	};
	static const uint32_t dc[][2] = {
		{ 0x1430, 0x03200280 }, { 0x1438, 0xc1780290 },		/* 800 (640), sync 656-752 */
		{ 0x1440, 0x020d01e0 }, { 0x1448, 0xc0f601ea },		/* 525 (480), sync 490-492 */
		{ 0x1518, 5 << 26 }, { 0x1408, W * 4 },			/* X8R8G8B8, bytes per line */
		{ 0x24d8, 0 }, { 0x24e0, H << 15 | W }, { 0x1810, H << 15 | W }, { 0x2510, 2 },
		{ 0x1cc0, 0x3000 }, { 0x1cd0, 0 }, { 0x14b8, 5 }, { 0x1418, 0x1111 },
		{ 0x1ccc, 1 }, { 0x2518, 1 },
	};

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
	HDMI[0] |= 2;				/* off while we change it */
	HDMI[0xe2] = HDMI[0xe3] = HDMI[0xe1] = 0;
	HDMI[0xe0] = 0x15;
	HDMI[0x1b0] |= 4;
	HDMI[0x1cc] = 0x0f;
	HDMI[0x1a0] = (HDMI[0x1a0] & ~2u) | 1;
	for (unsigned i = 0; i < sizeof(pll) / 2; i++)
		HDMI[0x100 + pll[i][0]] = pll[i][1];
	HDMI[0x1a0] &= ~1u;
	if (wait_bits(&HDMI[0x1a9], 1))
		return -1;
	HDMI[0x1ab] = 0x01;
	HDMI[0x1ac] = 0x50;
	HDMI[0x1ad] = 0x0d;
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

	for (unsigned i = 0; i < sizeof(dc) / 8; i++) {
		if (dc[i][0] == 0x1408)
			DC[0x1400 / 4] = (uint64_t)memory;
		DC[dc[i][0] / 4] = dc[i][1];
	}

	HDMI[0x05] = 3;				/* no picture and sound for now */
	HDMI[0x52] = 0;				/* DVI: a picture only */
	for (unsigned i = 0; i < sizeof(timing); i++)
		HDMI[8 + i] = timing[i];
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
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W / 2; x++)
			fb[y][x] = 0;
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
		uint64_t *p = &fb[TOP + 16 * y + i][4 * x];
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
	if (!fb || graphics)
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

void video_mode(int new_graphics, int keep)
{
	if (new_graphics && !keep)
		memset(picture, 0, sizeof(picture));
	if (new_graphics)
		default_palette();
	if (fb && (graphics || new_graphics))
		clear();
	graphics = new_graphics;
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
	if (!fb || !graphics)
		return;
	if (wait)
		wait_blank();
	for (int y = 0; y < GH; y++) {
		const uint8_t *s = picture + y * GW;
		uint64_t *d = fb[TOP + 2 * y];

		for (int x = 0; x < GW; x++) {
			uint64_t c = palette[s[x]];

			d[x] = d[x + W / 2] = c << 32 | c;
		}
	}
}

/* the functions of INT 10h for mode 13h; returns 0 if it is not one of them */
int video_int10(struct frame *f)
{
	unsigned first = f->a1 & 0xff, count = f->a2 & 0xffff;
	uint8_t *p = (uint8_t *)f->a3;

	switch (f->a0 >> 8 & 0xff) {
	case 0x0c:
	case 0x0d: {				/* write or read a pixel */
		unsigned x = f->a2 & 0xffff, y = f->a3 & 0xffff;

		if (!graphics || x >= GW || y >= GH)
			return 1;
		if ((f->a0 >> 8 & 0xff) == 0x0c)
			picture[y * GW + x] = f->a0;
		else
			f->a0 = (f->a0 & 0xff00) | picture[y * GW + x];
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
		f->a0 = (uint64_t)picture;
		return 1;
	case 0xf1:				/* new: show it; AL=1: at the vertical blank */
		show_picture(f->a0 & 1);
		return 1;
	}
	return 0;
}

int video_graphics(void) { return graphics; }
int video_works(void) { return fb != NULL; }
