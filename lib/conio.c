// SPDX-License-Identifier: GPL-2.0-or-later
#include <conio.h>
#include <dos.h>

int getch(void) { return dos_call(0x0700, 0, 0, 0) & 0xff; }
int getche(void) { return putch(getch()); }
int kbhit(void) { return (dos_call(0x0b00, 0, 0, 0) & 0xff) != 0; }
int putch(int c) { dos_call(0x0200, 0, 0, c & 0xff); return c; }

int cputs(const char *s)
{
	while (*s)
		putch(*s++);
	return 0;
}

static struct dosregs video(unsigned ax, unsigned bx, unsigned cx, unsigned dx)
{
	struct dosregs r = { .ax = ax, .bx = bx, .cx = cx, .dx = dx };

	int_call(0x10, &r);
	return r;
}

void clrscr(void)
{
	video(0x0600, 0x0700, 0, 24 << 8 | 79);
	gotoxy(1, 1);
}

void gotoxy(int x, int y) { video(0x0200, 0, 0, (y - 1) << 8 | (x - 1)); }
int wherex(void) { return (video(0x0300, 0, 0, 0).dx & 0xff) + 1; }
int wherey(void) { return (video(0x0300, 0, 0, 0).dx >> 8 & 0xff) + 1; }
