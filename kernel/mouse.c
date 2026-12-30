// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The mouse (INT 33h). The position is in the usual 640x200, also in text mode (8 per character)
 * and in mode 13h (x counts double). There is a cursor in text mode only.
 */
#include "kernel.h"

static int present, buttons, shown = -1;
static int wheel_steps, wheel_on;		/* down is positive; only for programs that asked for it (11h) */
static int x, y, min_x, max_x, min_y, max_y;
static int steps_x, steps_y;			/* since the last call of function 0Bh */
static int rest_x, rest_y, speed_x, speed_y;	/* steps for 8 units */
static struct { int count, x, y; } click[2][3];	/* pressed and released, per button */

static int limit(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

void mouse_reset(void)
{
	shown = -1;
	min_x = min_y = 0, max_x = 639, max_y = 199;
	x = 320, y = 100;
	speed_x = 8, speed_y = 16;
	steps_x = steps_y = rest_x = rest_y = 0;
	wheel_steps = wheel_on = 0;
	memset(click, 0, sizeof(click));
}

void mouse_connected(int yes) { present = yes; }

/* from the USB driver, with interrupts off */
void mouse_event(int dx, int dy, int now, int wheel)
{
	present = 1;
	wheel_steps = limit(wheel_steps - wheel, -127, 127);
	steps_x += dx, steps_y += dy;
	rest_x += dx * 8, rest_y += dy * 8;
	x = limit(x + rest_x / speed_x, min_x, max_x), rest_x %= speed_x;
	y = limit(y + rest_y / speed_y, min_y, max_y), rest_y %= speed_y;
	for (int b = 0; b < 3; b++)
		if ((now ^ buttons) >> b & 1) {
			int up = !(now >> b & 1);

			click[up][b].count++;
			click[up][b].x = x, click[up][b].y = y;
		}
	buttons = now & 7;
}

/* the character under the visible mouse cursor, or -1 */
int mouse_cell(void) { return present && shown >= 0 ? y / 8 * 80 + x / 8 : -1; }

void int33(struct frame *f)
{
	unsigned b = f->a1 & 0xffff;
	int lo = (int16_t)f->a2, hi = (int16_t)f->a3;

	switch (f->a0 & 0xffff) {
	case 0x00:
	case 0x21:
		mouse_reset();
		f->a0 = present ? 0xffff : 0;
		f->a1 = 3;
		break;
	case 0x01:
		if (shown < 0)
			shown++;
		break;
	case 0x02:
		shown--;
		break;
	case 0x03:
		f->a1 = buttons, f->a2 = x, f->a3 = y;
		if (wheel_on)
			f->a1 |= (wheel_steps & 0xff) << 8, wheel_steps = 0;
		break;
	case 0x04:
		x = limit(lo, min_x, max_x), y = limit(hi, min_y, max_y);
		break;
	case 0x05:
	case 0x06: {
		int up = (f->a0 & 0xffff) == 6;

		f->a0 = buttons;
		if (b > 2)
			break;
		f->a1 = click[up][b].count, f->a2 = click[up][b].x, f->a3 = click[up][b].y;
		click[up][b].count = 0;
		break;
	}
	case 0x07:
		min_x = lo < hi ? lo : hi, max_x = lo < hi ? hi : lo;
		min_x = limit(min_x, 0, 639), max_x = limit(max_x, 0, 639);
		x = limit(x, min_x, max_x);
		break;
	case 0x08:
		min_y = lo < hi ? lo : hi, max_y = lo < hi ? hi : lo;
		min_y = limit(min_y, 0, 199), max_y = limit(max_y, 0, 199);
		y = limit(y, min_y, max_y);
		break;
	case 0x0b:		/* signed 16-bit numbers */
		f->a2 = (uint16_t)steps_x, f->a3 = (uint16_t)steps_y;
		steps_x = steps_y = 0;
		break;
	case 0x0f:
		if (lo > 0 && hi > 0)
			speed_x = lo, speed_y = hi, rest_x = rest_y = 0;
		break;
	case 0x11:		/* the wheel, as CuteMouse does: from now on in BH of function 3 */
		f->a0 = 0x574d, f->a2 = 1;
		wheel_on = 1, wheel_steps = 0;
		break;
	case 0x24:
		f->a1 = 0x0800, f->a2 = 4 << 8;
		break;
	}
}
