/* SPDX-License-Identifier: GPL-2.0-or-later */
/* USB keyboards and mice: usb.c of the board (controller, hubs) and hid.c (reports) */
#pragma once
#include "kernel.h"

/* usb.c, for the rest of the kernel */
void usb_init(void);			/* start; prints what it finds; at most about 6 s */
void usb_poll(void);			/* from the clock interrupt and wait loops; short */
void usb_stop(void);			/* before a restart */

/* flags of key_event; the scan codes are those of set 1, Pause is E0 45 and Ctrl-Break E0 46 */
#define KEY_RELEASED 1
#define KEY_EXTENDED 2			/* E0 in front of the scan code */
#define KEY_REPEAT 4

/* hid.c, for usb.c */
enum { HID_NONE, HID_KEYBOARD, HID_MOUSE };
int hid_mouse_layout(const uint8_t *descriptor, int len);	/* before hid_attach; returns 0 for the boot protocol */
int hid_attach(int kind);		/* returns a number for the two below, or -1 */
void hid_report(int kind, int id, const uint8_t *report, int len);
void hid_detach(int kind, int id);	/* releases what was held down */
void hid_tick(uint64_t time);		/* key repeat */
