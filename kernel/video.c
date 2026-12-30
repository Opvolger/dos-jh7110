// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The screen, always 32 bits per pixel. 640x480 for the 80x25 text screen of bios.c and for mode 13h;
 * programs get more sizes, and true colour, with the VESA functions (VBE) at the end of this file. The
 * hardware is in kernel/<board>/.
 */
#include "kernel.h"

enum { COLS = 80, ROWS = 25 };

/* graphics modes: the numbers of VGA and VESA; 150h and up are our own */
struct mode { uint16_t nr, w, h, bits; };
static const struct mode modes[] = {
	{ 0x13, 320, 200, 8 }, { 0x150, 320, 240, 8 }, { 0x100, 640, 400, 8 }, { 0x101, 640, 480, 8 },
	{ 0x103, 800, 600, 8 }, { 0x105, 1024, 768, 8 }, { 0x151, 1280, 720, 8 }, { 0x107, 1280, 1024, 8 },
	{ 0x112, 640, 480, 32 }, { 0x115, 800, 600, 32 }, { 0x118, 1024, 768, 32 }, { 0x152, 1280, 720, 32 },
	{ 0x11b, 1280, 1024, 32 },
};
#ifndef LONG_LOOP
#define LONG_LOOP()			/* for a board that must do something each millisecond */
#endif
enum { MODES = sizeof(modes) / sizeof(*modes) };
static const struct mode *volatile mode;	/* NULL: text */
static int by_itself;				/* the clock interrupt shows the picture: the program does not */
static int dac8;				/* palette values have 8 bits instead of 6 */

static int fits(const struct mode *m) { return m->w <= MAX_W && m->h <= MAX_H; }

static uint32_t on_screen[ROWS * COLS];	/* the cells that are visible now; bit 16 = cursor */
static uint8_t picture[MAX_W * MAX_H] __attribute__((aligned(4096)));
static uint32_t palette[256];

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

static void clear(void)
{
	for (int i = 0; i < display.w * display.h / 2; i++)
		display.fb[i] = 0;
	memset(on_screen, 0xff, sizeof(on_screen));
	display_update(0, display.h);
}

void video_init(void)
{
	default_palette();
	memset(on_screen, 0xff, sizeof(on_screen));
	display_init();
}

static void draw_cell(int y, int x, uint32_t c)
{
	uint64_t fg = colors[c >> 8 & 15], bg = colors[c >> 12 & 15];
	uint64_t pair[4] = { bg << 32 | bg, fg << 32 | bg, bg << 32 | fg, fg << 32 | fg };
	const uint8_t *g = font[c & 0xff];

	for (int i = 0; i < 16; i++) {
		uint64_t *p = display.fb + (40 + 16 * y + i) * (640 / 2) + 4 * x;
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
	int first = ROWS, last = 0;		/* rows with changes */

	if (!display.fb || mode)
		return;
	for (int i = 0; i < ROWS * COLS; i++) {
		uint32_t c = cells[i] | (i == cursor ? 1u << 16 : 0);

		if (i == mouse)
			c ^= 0x7700;

		if (c != on_screen[i]) {
			on_screen[i] = c;
			draw_cell(i / COLS, i % COLS, c);
			if (i / COLS < first)
				first = i / COLS;
			last = i / COLS;
		}
	}
	if (first < ROWS)
		display_update(40 + 16 * first, 16 * (last - first + 1));
}

/* 3 = text; returns 0 if this mode is not there */
int video_mode(int nr, int keep)
{
	const struct mode *new = NULL;
	int ok;

	for (int i = 0; i < MODES; i++)
		if (modes[i].nr == nr && fits(&modes[i]))
			new = &modes[i];
	if (!new && nr != 3)
		return 0;
	if (!new && !mode)
		return 1;
	if (new == mode && keep)
		return 1;
	mode = NULL;
	ok = !display.fb || display_size(new ? new->w : 640, new ? new->h : 480);
	if (!ok)
		new = NULL;
	if (display.fb)
		clear();
	memset(picture, 0, sizeof(picture));
	default_palette();
	dac8 = 0;
	by_itself = 1;
	mode = new;
	return ok;
}

static void show_picture(int wait)
{
	const struct mode *m = mode;
	uint64_t *line;

	if (!display.fb || !m)
		return;
	if (wait)
		display_wait_blank();
	if (m->bits == 32) {			/* the program draws on the screen itself */
		display_update(0, display.h);
		return;
	}
	line = display.fb + (display.h - (m->w == 320 ? 2 : 1) * m->h) / 2 * (display.w / 2);
	for (int y = 0; y < m->h; y++) {
		LONG_LOOP();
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
			line += display.w / 2;
		}
	}
	display_update((display.h - (m->w == 320 ? 2 : 1) * m->h) / 2, (m->w == 320 ? 2 : 1) * m->h);
}

/* from the clock interrupt: for programs that only write in the picture, as on a PC */
void video_tick(void)
{
	if (by_itself)
		show_picture(0);
}

static void *picture_address(const struct mode *m)
{
	return m->bits == 32 && display.fb ? (void *)display.fb : picture;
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
	const char *name = display_name;
	static uint16_t list[MODES];		/* without 13h, with FFFFh at the end */
	unsigned bl = f->a1 & 0xff, nr = f->a1 & 0x1ff, count = f->a2 & 0xffff, first = f->a3 & 0xffff;
	uint8_t *p = (uint8_t *)f->a5;

	switch (f->a0 & 0xff) {
	case 0x00: {				/* about the card; to DI, 512 bytes */
		struct vbe_info i = { 0x41534556, 0x200, (uint64_t)name, 1, (uint64_t)list, MAX_W * MAX_H * 4 >> 16, 1,
				      (uint64_t)name, (uint64_t)name, (uint64_t)name };

		int n = 0;

		for (int m = 1; m < MODES; m++)
			if (fits(&modes[m]))
				list[n++] = modes[m].nr;
		list[n] = 0xffff;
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

			if (m->nr != (count & 0x1ff) || !fits(m))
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
			display_wait_blank();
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
int video_works(void) { return display.fb != NULL; }
