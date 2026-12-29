// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * What the BIOS does on a PC for the screen (INT 10h) and the keyboard (INT 16h), on a serial
 * terminal. The screen is 80x25. The terminal may have more lines, so the cursor only moves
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

	if (!now && t - last_update < 80000) {
		stale = 1;
		return;
	}
	stale = 0;
	/* the cursor blinks: 4 ticks on, 4 ticks off */
	video_text(cells[0], hidden || bios_ticks & 4 ? -1 : cy * COLS + cx);
	last_update = csr_read(time);
}

void screen_tick(void)
{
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
		video_mode((al & 0x7f) == 0x13, al >> 7);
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
		f->a0 = video_graphics() ? 40 << 8 | 0x13 : COLS << 8 | 3;
		f->a1 = bl;
		break;
	default:
		if (video_int10(f))
			return;
	}
	screen_update(0);
}

/* ---- keyboard ---- */

static int key = -1;		/* read ahead: character + scan code * 256 */
static int second = -1;		/* scan code that DOS still has to read, after a 0 */
static int unread = -1;		/* byte from the serial port */

/* the next byte of an escape sequence */
static int soon(void)
{
	uint64_t end = csr_read(time) + 80000;	/* 20 ms */
	int c;

	while ((c = uart_get()) < 0 && csr_read(time) < end)
		;
	return c;
}

static int scan_code(int c)
{
	static const char keys[] = "\0\0331234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./";
	static const char shift[] = "\0\0!@#$%^&*()_+\0\0QWERTYUIOP{}\0\0ASDFGHJKL:\"~\0|ZXCVBNM<>?";

	if (c == ' ')
		return 0x39;
	if (c == 10)
		return 0x1c;
	if (c > 0 && c < 27 && c != 8 && c != 9 && c != 13)
		c += 'a' - 1;		/* Ctrl + letter */
	for (unsigned i = 1; i < sizeof(keys) - 1; i++)
		if (keys[i] == c || shift[i] == c)
			return i;
	return 0;
}

static int escape_key(void)
{
	static const uint8_t tilde[] = { 0, 0x47, 0x52, 0x53, 0x4f, 0x49, 0x51, 0x47, 0x4f, 0, 0,
		0x3b, 0x3c, 0x3d, 0x3e, 0x3f, 0, 0x40, 0x41, 0x42, 0x43, 0x44, 0, 0x85, 0x86 };
	int c = soon(), arg[2] = { 0, 0 }, n = 0;

	if (c != '[' && c != 'O') {
		unread = c;
		return 0x011b;
	}
	while ((c = soon()) >= 0 && c < 0x40) {
		if (c == ';')
			n++;
		else if (n < 2 && c >= '0' && c <= '9' && arg[n] < 100)
			arg[n] = arg[n] * 10 + c - '0';
	}
	switch (c) {
	case 'A': return 0x4800;
	case 'B': return 0x5000;
	case 'C': return arg[1] == 5 ? 0x7400 : 0x4d00;
	case 'D': return arg[1] == 5 ? 0x7300 : 0x4b00;
	case 'H': return 0x4700;
	case 'F': return 0x4f00;
	case 'P': case 'Q': case 'R': case 'S': return (0x3b + c - 'P') << 8;
	case '~': return arg[0] < (int)sizeof(tilde) && tilde[arg[0]] ? tilde[arg[0]] << 8 : -1;
	}
	return -1;
}

static int peek_key(void)
{
	int c;

	if (key >= 0)
		return key;
	c = unread >= 0 ? unread : uart_get();
	unread = -1;
	if (c <= 0)
		return -1;
	if (c == 0x1b)
		return key = escape_key();
	if (c == 0x7f)			/* the Backspace key of a terminal */
		c = '\b';
	return key = scan_code(c) << 8 | c;
}

/* INTs run with interrupts off. A program that asks for a key again and again must not stop the
   clock and the screen */
static void allow_interrupts(void)
{
	csr_set(sstatus, SSTATUS_SIE);
	csr_clear(sstatus, SSTATUS_SIE);
	if (stale)
		screen_update(0);
}

static int wait_key(void)
{
	int k;

	screen_update(1);
	/* wfi also wakes up when interrupts are off here; they are handled after csr_set */
	while ((k = peek_key()) < 0) {
		asm volatile("wfi");
		allow_interrupts();
	}
	return k;
}

int con_peek(void)
{
	int k;

	if (second >= 0)
		return second;
	k = peek_key();
	if (k < 0)
		allow_interrupts();
	return k < 0 ? -1 : k & 0xff;
}

int con_getc(void)
{
	int k = second;

	second = -1;
	if (k >= 0)
		return k;
	k = wait_key();
	key = -1;
	if (!(k & 0xff))
		second = k >> 8;
	return k & 0xff;
}

void int16(struct frame *f)
{
	int k;

	switch (f->a0 >> 8 & 0xff) {
	case 0x00:
	case 0x10:
		f->a0 = wait_key();
		key = second = -1;
		break;
	case 0x01:
	case 0x11:
		k = peek_key();
		if (k < 0)
			allow_interrupts();
		f->a6 = k < 0 ? 0x40 : 0;
		if (k >= 0)
			f->a0 = k;
		break;
	case 0x02:
	case 0x12:		/* no Shift, Ctrl or Alt keys on a serial line */
		f->a0 = 0;
		break;
	}
}
