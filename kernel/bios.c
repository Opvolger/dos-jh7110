// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * What the BIOS does on a PC for the screen (INT 10h), on a serial terminal. The screen is 80x25. The terminal may have more lines, so the cursor only moves
 * relative to where it is; they are in sync from the start or after the screen is cleared.
 * The HDMI screen (video.c) shows the same cells.
 */
#include "kernel.h"

enum { COLS = 80, ROWS = 25, NORMAL = 7 };
static uint16_t cells[ROWS][COLS];	/* character + attribute * 256, as at B800:0000 */
static int cx, cy, hidden;		/* cursor */
static int pen = NORMAL;		/* attribute for new text, from escape sequences */
static int shown = NORMAL;		/* attribute the terminal uses now */

/* Drawing costs much more than sending a character, so not more than 50 times per second; the
   rest is done at the next clock tick or before waiting for a key */
static uint64_t last_update;
static int stale;

void screen_update(int now)
{
	uint64_t t = csr_read(time);

	if (!now && t - last_update < 20 * TIMER_MS) {
		stale = 1;
		return;
	}
	stale = 0;
	/* the cursor blinks: 4 ticks on, 4 ticks off */
	video_text(cells[0], hidden || bios_ticks & 4 ? -1 : cy * COLS + cx,
		   mouse_cell());
	last_update = csr_read(time);
}

void screen_idle(void)
{
	if (stale)
		screen_update(0);
}

void screen_tick(void)
{
	video_tick();
	if (stale || !(bios_ticks & 3))
		screen_update(1);
}

static void out(const char *s)
{
	while (*s)
		uart_put(*s++);
}

static void out_num(unsigned n)
{
	if (n >= 10)
		out_num(n / 10);
	uart_put('0' + n % 10);
}

static void escape(int n, char what)
{
	if (n > 0) {
		out("\033[");
		out_num(n);
		uart_put(what);
	}
}

static void color(int attr)
{
	static const char ansi[] = "04261537";

	if (attr == shown)
		return;
	shown = attr;
	out("\033[0");
	if (attr != NORMAL) {
		if (attr & 8)
			out(";1");
		if (attr & 0x80)
			out(";5");
		out(";3"), uart_put(ansi[attr & 7]);
		out(";4"), uart_put(ansi[attr >> 4 & 7]);
	}
	uart_put('m');
}

/* move the cursor of the terminal; the column it is in does not matter */
static void move(int from_y, int x, int y)
{
	uart_put('\r');
	escape(from_y - y, 'A');
	escape(y - from_y, 'B');
	escape(x, 'C');
}

static void fill(int y, int x1, int x2, int attr)
{
	for (; x1 <= x2; x1++)
		cells[y][x1] = attr << 8 | ' ';
}

static void clear_screen(int attr)
{
	for (int y = 0; y < ROWS; y++)
		fill(y, 0, COLS - 1, attr);
	color(attr);
	out("\033[H\033[2J");
	color(pen);
	move(0, cx, cy);
}

/* show part of a line again */
static void draw(int y, int x1, int x2)
{
	move(cy, x1, y);
	for (; x1 <= x2; x1++) {
		int c = cells[y][x1] & 0xff;
		color(cells[y][x1] >> 8);
		uart_put(c < ' ' || c == 0x7f ? ' ' : c);
	}
	color(pen);
	move(y, cx, cy);
}

static void line_feed(void)
{
	if (cy < ROWS - 1) {
		cy++;
		return;
	}
	for (int y = 0; y < ROWS - 1; y++)
		for (int x = 0; x < COLS; x++)
			cells[y][x] = cells[y + 1][x];
	fill(ROWS - 1, 0, COLS - 1, pen);
}

/* a number of the escape sequence for colours */
static void set_pen(int n)
{
	static const uint8_t vga[8] = { 0, 4, 2, 6, 1, 5, 3, 7 };

	if (n == 0)
		pen = NORMAL;
	else if (n == 1)
		pen |= 8;
	else if (n == 7)
		pen = 0x70;
	else if (n >= 30 && n <= 37)
		pen = (pen & ~7) | vga[n - 30];
	else if (n >= 40 && n <= 47)
		pen = (pen & ~0x70) | vga[n - 40] << 4;
}

static int limit(int v, int max) { return v < 0 ? 0 : v > max ? max : v; }

/* escape sequences of a program go to the terminal; follow what they do to the cursor */
static int ansi(int c)
{
	static int state, arg[8], n;

	if (state == 0) {
		if (c != 0x1b)
			return 0;
		state = 1;
	} else if (state == 1) {
		state = c == '[' ? 2 : 0;
		memset(arg, 0, sizeof(arg));
		n = 0;
	} else if (c >= '0' && c <= '9') {
		if (n < 8 && arg[n] < 1000)
			arg[n] = arg[n] * 10 + c - '0';
	} else if (c == ';') {
		if (n < 8)
			n++;
	} else if (c >= 0x40) {
		int count = arg[0] ? arg[0] : 1;

		state = 0;
		switch (c) {
		case 'A': cy = limit(cy - count, ROWS - 1); break;
		case 'B': cy = limit(cy + count, ROWS - 1); break;
		case 'C': cx = limit(cx + count, COLS - 1); break;
		case 'D': cx = limit(cx - count, COLS - 1); break;
		case 'H': case 'f':
			cy = limit(count - 1, ROWS - 1);
			cx = limit(arg[1] - 1, COLS - 1);
			break;
		case 'J':
			if (arg[0] == 2)	/* ANSI.SYS also moves the cursor */
				for (int y = 0; y < ROWS; y++)
					fill(y, 0, COLS - 1, pen);
			break;
		case 'm':
			for (int i = 0; i <= n && i < 8; i++)
				set_pen(arg[i]);
			shown = pen;
			break;
		case 'K':
			fill(cy, cx, COLS - 1, pen);
			break;
		}
	}
	uart_put(c);
	return 1;
}

static void put(int c)
{
	if (ansi(c))
		return;
	switch (c) {
	case '\r':
		cx = 0;
		uart_put(c);
		return;
	case '\n':
		line_feed();
		uart_put(c);
		return;
	case '\b':
		if (cx > 0) {
			cx--;
			uart_put(c);
		}
		return;
	case '\t':
		do
			put(' ');
		while (cx % 8);
		return;
	case 7:
		uart_put(c);
		sound_tone(800, 150);
		return;
	}
	if (!c)
		return;
	cells[cy][cx] = pen << 8 | c;
	uart_put(c < ' ' || c == 0x7f ? ' ' : c);	/* a serial terminal has no picture for these */
	if (++cx == COLS) {		/* at once, like the BIOS */
		cx = 0;
		line_feed();
		out("\r\n");
	}
}

void con_putc(int c)
{
	put(c & 0xff);
	screen_update(0);
}

static void scroll(int n, int attr, int y1, int x1, int y2, int x2)
{
	int down = n < 0, count = down ? -n : n;

	x2 = limit(x2, COLS - 1), y2 = limit(y2, ROWS - 1);
	if (x1 > x2 || y1 > y2)
		return;
	if (count == 0 || count > y2 - y1)
		count = y2 - y1 + 1;
	if (count == ROWS && x1 == 0 && x2 == COLS - 1) {
		clear_screen(attr);
		return;
	}
	for (int i = 0; i <= y2 - y1; i++) {
		int y = down ? y2 - i : y1 + i, from = down ? y - count : y + count;

		if (from < y1 || from > y2)
			fill(y, x1, x2, attr);
		else
			for (int x = x1; x <= x2; x++)
				cells[y][x] = cells[from][x];
	}
	for (int y = y1; y <= y2; y++)
		draw(y, x1, x2);
}

void int10(struct frame *f)
{
	unsigned ah = f->a0 >> 8 & 0xff, al = f->a0 & 0xff;
	unsigned bh = f->a1 >> 8 & 0xff, bl = f->a1 & 0xff;
	unsigned count = f->a2 & 0xffff, dh = f->a3 >> 8 & 0xff, dl = f->a3 & 0xff;

	switch (ah) {
	case 0x00:		/* set mode: 80x25 text, or 13h; bit 7 = do not clear */
		pen = NORMAL;
		cx = cy = 0;
		video_mode((al & 0x7f) == 0x13 ? 0x13 : 3, al >> 7);
		if (al < 0x80 && (al & 0x7f) != 0x13)
			clear_screen(NORMAL);
		break;
	case 0x01:		/* cursor shape; a terminal can only hide it */
		if (hidden != !!(count & 0x2000)) {
			hidden = !hidden;
			out(hidden ? "\033[?25l" : "\033[?25h");
		}
		break;
	case 0x02: {		/* move the cursor */
		int old = cy;

		cx = limit(dl, COLS - 1), cy = limit(dh, ROWS - 1);
		move(old, cx, cy);
		break;
	}
	case 0x03:		/* where is the cursor? */
		f->a2 = 0x0607;
		f->a3 = cy << 8 | cx;
		break;
	case 0x06:
	case 0x07:		/* scroll up or down, or clear */
		scroll(ah == 6 ? (int)al : -(int)al, bh, count >> 8, count & 0xff, dh, dl);
		break;
	case 0x08:
		f->a0 = cells[cy][cx];
		break;
	case 0x09:
	case 0x0a:		/* write a character, the cursor stays */
		for (unsigned x = cx, y = cy; count; count--) {
			cells[y][x] = al | (ah == 9 ? bl << 8 : cells[y][x] & 0xff00);
			if (++x == COLS || count == 1) {
				draw(y, y == (unsigned)cy ? cx : 0, x - 1);
				x = 0;
				if (++y == ROWS)
					break;
			}
		}
		break;
	case 0x0e:
		put(al);
		break;
	case 0x0f:
		f->a0 = video_graphics() ? 40 << 8 | (video_graphics() & 0x7f) : COLS << 8 | 3;
		f->a1 = bl;
		break;
	default:
		if (video_int10(f))
			return;
	}
	screen_update(0);
}
