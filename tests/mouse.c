// SPDX-License-Identifier: GPL-2.0-or-later
/* Host test of the mouse in kernel/hid.c: report descriptors as different mice have them */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include "usb.h"

static int dx, dy, b, w, n;
void mouse_event(int x, int y, int buttons, int wheel) { dx = x, dy = y, b = buttons, w = wheel, n++; }
void mouse_connected(int yes) { (void)yes; }
void key_event(int scan, int flags) { (void)scan, (void)flags; }
#define CHECK(c) do { if (!(c)) { printf("FAILED line %d: %s (%d %d %d %d, %d)\n", __LINE__, #c, dx, dy, b, w, n); exit(1); } } while (0)
#define ARRAY(...) (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ })
static int id;
static int attach(const uint8_t *d, int len) { int ok = hid_mouse_layout(d, len); id = hid_attach(HID_MOUSE); return ok; }
static void report(const uint8_t *r, int len) { n = 0; hid_report(HID_MOUSE, id, r, len); }
#define BUTTONS 5, 9, 0x19, 1, 0x29, 3, 0x15, 0, 0x25, 1, 0x95, 3, 0x75, 1, 0x81, 2, 0x95, 1, 0x75, 5, 0x81, 3

int main(void)
{
	/* nothing known: the boot protocol, 3 or 4 bytes */
	CHECK(!attach(NULL, 0));
	report(ARRAY(5, 0xff, 2)); CHECK(n == 1 && dx == -1 && dy == 2 && b == 5 && !w);
	report(ARRAY(0, 1, 0x80, 0xff)); CHECK(dx == 1 && dy == -128 && !b && w == -1);
	hid_detach(HID_MOUSE, id);

	/* a report number, X and Y of 12 bits, wheel, and a second report for the keys of a keyboard */
	CHECK(attach(ARRAY(5, 1, 9, 2, 0xa1, 1, 0x85, 2, 9, 1, 0xa1, 0, 5, 9, 0x19, 1, 0x29, 0x10, 0x15, 0, 0x25, 1, 0x95, 0x10, 0x75, 1, 0x81, 2,
		5, 1, 0x16, 1, 0xf8, 0x26, 0xff, 7, 0x75, 12, 0x95, 2, 9, 0x30, 9, 0x31, 0x81, 6, 0x15, 0x81, 0x25, 0x7f, 0x75, 8, 0x95, 1, 9, 0x38, 0x81, 6,
		5, 12, 0x0a, 0x38, 2, 0x95, 1, 0x81, 6, 0xc0, 0xc0,
		5, 12, 9, 1, 0xa1, 1, 0x85, 3, 0x75, 16, 0x95, 2, 0x15, 1, 0x26, 0xff, 2, 0x19, 1, 0x2a, 0xff, 2, 0x81, 0, 0xc0)));
	report(ARRAY(2, 6, 0, 0xfe, 0x3f, 0, 0xff, 0)); CHECK(n == 1 && dx == -2 && dy == 3 && b == 6 && w == -1);
	report(ARRAY(3, 7, 7, 7, 7)); CHECK(!n);
	hid_detach(HID_MOUSE, id);

	/* X and Y of 16 bits, the wheel in between in a collection of its own with push and pop */
	CHECK(attach(ARRAY(5, 1, 9, 2, 0xa1, 1, 9, 1, 0xa1, 0, BUTTONS, 5, 1, 9, 0x30, 9, 0x31, 0x16, 1, 0x80, 0x26, 0xff, 0x7f, 0x75, 16, 0x95, 2,
		0x81, 6, 0xa4, 0xa1, 2, 9, 0x48, 0x75, 2, 0x95, 1, 0xb1, 2, 0x75, 6, 0xb1, 3, 9, 0x38, 0x75, 8, 0x81, 6, 0xc0, 0xb4, 0xc0, 0xc0)));
	report(ARRAY(1, 0x2c, 1, 0xd4, 0xfe, 1)); CHECK(dx == 300 && dy == -300 && b == 1 && w == 1);
	hid_detach(HID_MOUSE, id);

	/* a tablet has absolute places: then the boot protocol; so has rubbish */
	CHECK(!attach(ARRAY(5, 1, 9, 2, 0xa1, 1, BUTTONS, 5, 1, 9, 0x30, 9, 0x31, 0x75, 16, 0x95, 2, 0x81, 2, 0xc0)));
	hid_detach(HID_MOUSE, id);
	srand(1);
	for (int i = 0; i < 2000000; i++) {
		uint8_t d[64], r[8];

		for (int k = 0; k < 64; k++)
			d[k] = rand() >> 8;
		for (int k = 0; k < 8; k++)
			r[k] = rand() >> 8;
		attach(d, rand() % 65);
		report(r, rand() % 9);
		hid_detach(HID_MOUSE, id);
	}
	puts("mouse: ok");
	return 0;
}
