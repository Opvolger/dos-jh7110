// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Reports of USB keyboards (in the HID boot protocol) and mice, made into key presses with PC scan
 * codes and mouse movement. In the boot protocol many mice are silent about their wheel, so the
 * place of everything in a report comes from the report descriptor of the mouse. All keyboards act as one keyboard, and all mice as one mouse.
 */
#include "usb.h"

#define MAX_HID 8
#define E0 0x80				/* in the table: extended key */
#define REPEAT_DELAY (500 * TIMER_MS)
#define REPEAT_NEXT (50 * TIMER_MS)	/* with polling at 18.2 Hz: once per clock tick */

static struct { uint8_t used, old[8]; } keyboard[MAX_HID];
/* where the values are in a report of a mouse, in bits; size 0: it is not there */
struct field { uint16_t at; uint8_t size; };
struct layout { uint8_t report; struct field button[3], x, y, wheel; };	/* report: first byte, or 0: none */
static const struct layout boot_mouse = { 0, { { 0, 1 }, { 1, 1 }, { 2, 1 } }, { 8, 8 }, { 16, 8 }, { 24, 8 } };
static struct layout next_mouse;		/* of the mouse that is being set up */
static struct { uint8_t used, buttons; struct layout l; } mouse[MAX_HID];
static uint8_t down[256];		/* per key: on how many keyboards is it down? */
static int repeating;			/* HID key number, or 0 */
static uint64_t repeat_at, last_time;

/* HID key number -> scan code of set 1 */
static const uint8_t scan_codes[0x66] = {
	[0x04] = 0x1e, 0x30, 0x2e, 0x20, 0x12, 0x21, 0x22, 0x23, 0x17, 0x24, 0x25, 0x26, 0x32,	/* A-M */
	0x31, 0x18, 0x19, 0x10, 0x13, 0x1f, 0x14, 0x16, 0x2f, 0x11, 0x2d, 0x15, 0x2c,		/* N-Z */
	0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b,				/* 1-9, 0 */
	0x1c, 0x01, 0x0e, 0x0f, 0x39, 0x0c, 0x0d, 0x1a, 0x1b,	/* Enter Esc Backsp Tab Space - = [ ] */
	0x2b, 0x2b, 0x27, 0x28, 0x29, 0x33, 0x34, 0x35, 0x3a,	/* \ # ; ' ` , . / Caps Lock */
	0x3b, 0x3c, 0x3d, 0x3e, 0x3f, 0x40, 0x41, 0x42, 0x43, 0x44, 0x57, 0x58,			/* F1-F12 */
	0x37 | E0, 0x46, 0x45 | E0,				/* Print Screen, Scroll Lock, Pause */
	0x52 | E0, 0x47 | E0, 0x49 | E0, 0x53 | E0, 0x4f | E0, 0x51 | E0,	/* Ins Home PgUp Del End PgDn */
	0x4d | E0, 0x4b | E0, 0x50 | E0, 0x48 | E0,		/* right, left, down, up */
	0x45, 0x35 | E0, 0x37, 0x4a, 0x4e, 0x1c | E0,		/* Num Lock, keypad / * - + Enter */
	0x4f, 0x50, 0x51, 0x4b, 0x4c, 0x4d, 0x47, 0x48, 0x49, 0x52, 0x53,	/* keypad 1-9, 0, . */
	0x56, 0x5d | E0,					/* key next to left Shift, menu */
};
/* bits 0-7 of the first byte: left Ctrl, Shift, Alt, Windows and the same right; keys E0-E7 */
static const uint8_t modifiers[8] = { 0x1d, 0x2a, 0x38, 0x5b | E0, 0x1d | E0, 0x36, 0x38 | E0, 0x5c | E0 };

static void send(int key, int flags)
{
	static int ctrl_break;
	int scan = key >= 0xe0 ? modifiers[key - 0xe0] : key < (int)sizeof(scan_codes) ? scan_codes[key] : 0;

	if (key == 0x48) {				/* Ctrl-Pause is Ctrl-Break, also when it is released */
		if (!(flags & KEY_RELEASED))
			ctrl_break = down[0xe0] || down[0xe4];
		if (ctrl_break)
			scan = 0x46 | E0;
	}
	if (scan)
		key_event(scan & 0x7f, flags | (scan & E0 ? KEY_EXTENDED : 0));
}

static void press(int key)
{
	if (down[key]++)
		return;
	send(key, 0);
	/* as on a PC a new key ends the repeat of the old one; Lock keys, Pause and Shift do not repeat */
	repeating = key >= 0xe0 || key == 0x39 || key == 0x47 || key == 0x48 || key == 0x53 ? 0 : key;
	repeat_at = last_time + REPEAT_DELAY;
}

static void release(int key)
{
	if (!down[key] || --down[key])
		return;
	if (key == repeating)
		repeating = 0;
	send(key, KEY_RELEASED);
}

static int has(const uint8_t *keys, int n, int key)
{
	while (n--)
		if (keys[n] == key)
			return 1;
	return 0;
}

static void keyboard_report(int id, const uint8_t *report, int len)
{
	uint8_t *old = keyboard[id].old, new[8] = { 0 };
	int i, changed;

	if (len < 3)
		return;
	memcpy(new, report, len < 8 ? len : 8);
	for (i = 2; i < 8; i++)
		if (new[i] >= 1 && new[i] <= 3)		/* too many keys: only Shift and so on are valid */
			memcpy(new + 2, old + 2, 6);
	for (changed = old[0] ^ new[0], i = 0; i < 8; i++)
		if (changed >> i & 1)
			(new[0] >> i & 1 ? press : release)(0xe0 + i);
	/* a key can be listed twice: count it once */
	for (i = 2; i < 8; i++)
		if (old[i] && !has(new + 2, 6, old[i]) && !has(old + 2, i - 2, old[i]))
			release(old[i]);
	for (i = 2; i < 8; i++)
		if (new[i] && !has(old + 2, 6, new[i]) && !has(new + 2, i - 2, new[i]))
			press(new[i]);
	memcpy(old, new, 8);
}

static int all_buttons(void)
{
	int b = 0;

	for (int i = 0; i < MAX_HID; i++)
		b |= mouse[i].buttons;
	return b;
}

/* HID 1.11, 6.2.2: a list of items, that say what the next bits of a report are */
int hid_mouse_layout(const uint8_t *p, int len)
{
	struct layout l = { 0 };
	const uint8_t *end = p + len;
	unsigned page = 0, size = 0, count = 0, id = 0, at = 0, usage[16], usages = 0, first = 0;
	struct { unsigned page, size, count, id; } saved = { 0 };

	next_mouse = boot_mouse;
	while (p < end) {
		unsigned item = *p++, n = (item & 3) == 3 ? 4 : item & 3;
		uint32_t v = 0;

		if (item == 0xfe || p + n > end)	/* long items are not in use */
			break;
		for (unsigned i = 0; i < n; i++)
			v |= (uint32_t)*p++ << 8 * i;
		switch (item & 0xfc) {
		case 0x04: page = v; break;
		case 0x74: size = v; break;
		case 0x94: count = v; break;
		case 0x84:				/* the next report; its number is the first byte */
			if (v != id)
				id = v, at = 8;
			break;
		case 0xa4: saved.page = page, saved.size = size, saved.count = count, saved.id = id; break;
		case 0xb4: page = saved.page, size = saved.size, count = saved.count, id = saved.id; break;
		case 0x08:
			if (usages < 16)
				usage[usages++] = v;
			break;
		case 0x18: first = v; break;
		case 0x28:
			for (; first <= v && usages < 16; first++)
				usage[usages++] = first;
			break;
		case 0x80:				/* input */
			if (size > 32 || count > 512)
				return 0;
			for (unsigned i = 0; i < count && !(v & 1); i++) {
				unsigned u = usages ? usage[i < usages ? i : usages - 1] : 0;
				struct field f = { at + i * size, size }, *to = NULL;

				if (page == 9 && u >= 1 && u <= 3)
					to = &l.button[u - 1];
				else if (page == 1 && v & 4)	/* relative: not a tablet */
					to = u == 0x30 ? &l.x : u == 0x31 ? &l.y : u == 0x38 ? &l.wheel : NULL;
				if (!to || to->size || !size)
					continue;
				if (!l.report && !l.x.size && !l.button[0].size)
					l.report = id;
				if (l.report == id)
					*to = f;
			}
			at += size * count;
			/* fall through */
		case 0x90: case 0xb0: case 0xa0: case 0xc0:	/* output, feature, collection */
			usages = first = 0;
			break;
		}
	}
	if (!l.x.size || !l.y.size || !l.button[0].size)
		return 0;
	next_mouse = l;
	return 1;
}

static int field(const uint8_t *report, int len, struct field f)
{
	uint32_t v = 0;

	if (!f.size || f.at + f.size > len * 8)
		return 0;
	for (int i = 0; i < f.size; i++)
		v |= (uint32_t)(report[(f.at + i) / 8] >> (f.at + i) % 8 & 1) << i;
	return f.size == 1 ? (int)v : (int32_t)(v << (32 - f.size)) >> (32 - f.size);
}

void hid_report(int kind, int id, const uint8_t *report, int len)
{
	if (kind == HID_KEYBOARD) {
		keyboard_report(id, report, len);
	} else if (kind == HID_MOUSE && len >= 3) {
		const struct layout *l = &mouse[id].l;

		if (l->report && report[0] != l->report)
			return;
		mouse[id].buttons = 0;
		for (int i = 0; i < 3; i++)
			mouse[id].buttons |= field(report, len, l->button[i]) << i;
		mouse_event(field(report, len, l->x), field(report, len, l->y), all_buttons(), field(report, len, l->wheel));
	}
}

int hid_attach(int kind)
{
	for (int i = 0; i < MAX_HID; i++) {
		if (kind == HID_KEYBOARD && !keyboard[i].used) {
			memset(&keyboard[i], 0, sizeof(keyboard[i]));
			keyboard[i].used = 1;
			return i;
		}
		if (kind == HID_MOUSE && !mouse[i].used) {
			mouse[i].buttons = 0;
			mouse[i].used = 1;
			mouse[i].l = next_mouse;
			mouse_connected(1);
			return i;
		}
	}
	return -1;
}

void hid_detach(int kind, int id)
{
	static const uint8_t nothing[8];

	if (kind == HID_KEYBOARD) {
		keyboard_report(id, nothing, 8);
		keyboard[id].used = 0;
	} else if (kind == HID_MOUSE) {
		int held = mouse[id].buttons;

		mouse[id].buttons = mouse[id].used = 0;
		if (held)
			mouse_event(0, 0, all_buttons(), 0);
		for (id = 0; id < MAX_HID && !mouse[id].used; id++)
			;
		mouse_connected(id < MAX_HID);
	}
}

void hid_tick(uint64_t time)
{
	last_time = time;
	if (!repeating || (int64_t)(time - repeat_at) < 0)
		return;
	send(repeating, KEY_REPEAT);
	repeat_at += REPEAT_NEXT;
	if ((int64_t)(time - repeat_at) >= 0)	/* late: do not catch up */
		repeat_at = time + REPEAT_NEXT;
}
