// SPDX-License-Identifier: GPL-2.0-or-later
/* MOUSTEST.EXE: shows what the mouse does (INT 33h), until a key is pressed */
#include <conio.h>
#include <dos.h>
#include <stdio.h>

static union REGPACK call(int ax)
{
	union REGPACK r = { 0 };

	r.x.ax = ax;
	intr(0x33, &r);
	return r;
}

int main(void)
{
	int x = 0, y = 0, wheel = 0, old = -1;

	if (call(0).x.ax != 0xffff)
		return printf("There is no mouse\n"), 1;
	if (call(0x11).x.ax != 0x574d)
		return printf("The driver does not know the wheel\n"), 1;
	call(0x0b);
	printf("Move the mouse, press its buttons and turn the wheel; a key ends this\n");
	while (!kbhit()) {
		union REGPACK r = call(0x0b), b = call(3);
		int dx = (int16_t)r.x.cx, dy = (int16_t)r.x.dx, turn = (int8_t)(b.x.bx >> 8), buttons = b.x.bx & 7;

		if (!dx && !dy && !turn && buttons == old)
			continue;
		x += dx, y += dy, wheel += turn, old = buttons;
		printf("x %d y %d wheel %d buttons %s%s%s\n", x, y, wheel, buttons & 1 ? "left " : "", buttons & 4 ? "middle " : "",
		       buttons & 2 ? "right" : "");
		fflush(stdout);
	}
	getch();
	return 0;
}
