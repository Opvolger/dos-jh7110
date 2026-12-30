// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The keyboard (INT 16h): keys from the serial terminal and from a USB keyboard. A key is a word,
 * character + scan code * 256, as on a PC.
 */
#include "kernel.h"

static int key = -1;		/* read ahead: character + scan code * 256 */
static int second = -1;		/* scan code that DOS still has to read, after a 0 */
static int unread = -1;		/* byte from the serial port */

/* the next byte of an escape sequence */
static int soon(void)
{
	uint64_t end = csr_read(time) + 20 * TIMER_MS;
	int c;

	while ((c = uart_get()) < 0 && csr_read(time) < end)
		;
	return c;
}

/* characters of the keys, by scan code: US keyboard */
static const char keys[] = "\0\0331234567890-=\b\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./";
static const char shifted[] = "\0\0!@#$%^&*()_+\0\0QWERTYUIOP{}\0\0ASDFGHJKL:\"~\0|ZXCVBNM<>?";

static int scan_code(int c)
{
	if (c == ' ')
		return 0x39;
	if (c == 10)
		return 0x1c;
	if (c > 0 && c < 27 && c != 8 && c != 9 && c != 13)
		c += 'a' - 1;		/* Ctrl + letter */
	for (unsigned i = 1; i < sizeof(keys) - 1; i++)
		if (keys[i] == c || shifted[i] == c)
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

/* ---- USB keyboard: scan codes to INT 16h keys ---- */

enum { KEY_RELEASED = 1, KEY_EXTENDED = 2, KEY_REPEAT = 4 };
static uint16_t typed[32];		/* INT 16h keys that are not read yet */
static unsigned typed_head, typed_tail;
static uint16_t events[64];		/* for games: see INT 16h, AH=F0h */
static unsigned event_head, event_tail;
static int event_mode;
static uint8_t down[256];		/* index: scan code, + 128 for an extended key */
static int caps, num, scroll_lock, want_restart;

#define SHIFT (down[0x2a] | down[0x36])
#define CTRL (down[0x1d] | down[0x9d])
#define ALT (down[0x38] | down[0xb8])

static void add_event(int scan, int flags)
{
	if (event_head - event_tail < 64)
		events[event_head++ % 64] = scan | (flags & KEY_EXTENDED ? 0x100 : 0)
			| (flags & KEY_RELEASED ? 0x200 : 0);
}

/* the INT 16h value of a key, or -1 */
static int key_value(int s, int ext)
{
	static const uint8_t ctrl_pad[] = { 0x77, 0x8d, 0x84, 0x8e, 0x73, 0x8f, 0x74, 0x90, 0x75, 0x91, 0x76, 0x92, 0x93 };
	int c;

	if (s >= 0x3b && s <= 0x44)		/* F1-F10 */
		return (ALT ? s + 0x2d : CTRL ? s + 0x23 : SHIFT ? s + 0x19 : s) << 8;
	if (s == 0x57 || s == 0x58)		/* F11, F12 */
		return (s - 0x57 + (ALT ? 0x8b : CTRL ? 0x89 : SHIFT ? 0x87 : 0x85)) << 8;
	if (s >= 0x47 && s <= 0x53) {		/* keypad and the keys that look like it */
		c = "789-456+1230."[s - 0x47];
		if (!ext && (c == '-' || c == '+' || (num != !!SHIFT && !CTRL && !ALT)))
			return s << 8 | c;
		return (CTRL ? ctrl_pad[s - 0x47] : s) << 8;
	}
	if (s == 0x46)				/* Ctrl-Break */
		return ext && CTRL ? 3 : -1;
	if (s == 0x37)
		return ext ? -1 : 0x372a;
	if (ext && s == 0x35)
		return 0x352f;
	if (s == 0x39)
		return 0x3920;
	if (ext && s != 0x1c)
		return -1;
	c = s == 0x56 ? '\\' : s < (int)sizeof(keys) - 1 ? keys[s] : 0;
	if (!c)
		return -1;
	if (ALT)
		return (s >= 2 && s <= 13 ? s + 0x76 : s) << 8;
	if (CTRL) {
		if (c >= 'a' && c <= 'z')
			return s << 8 | (c & 31);
		switch (c) {
		case '[': return s << 8 | 27;
		case '\\': return s << 8 | 28;
		case ']': return s << 8 | 29;
		case '6': return s << 8 | 30;
		case '-': return s << 8 | 31;
		case '2': return s << 8;
		case '\r': return s << 8 | 10;
		case '\b': return s << 8 | 127;
		case '\t': return 0x9400;
		case 27: return s << 8 | 27;
		}
		return -1;
	}
	if (SHIFT && s == 0x0f)
		return 0x0f00;
	if (c >= 'a' && c <= 'z' ? caps != !!SHIFT : !!SHIFT)
		c = s == 0x56 ? '|' : shifted[s] ? shifted[s] : c;
	return s << 8 | c;
}

/* from the USB driver, with interrupts off: scan is a PC scan code (set 1) */
void key_event(int scan, int flags)
{
	int index = scan | (flags & KEY_EXTENDED ? 0x80 : 0), v;

	if (!(flags & KEY_REPEAT)) {
		down[index] = !(flags & KEY_RELEASED);
		if (event_mode)
			add_event(scan, flags);
	}
	if (flags & KEY_RELEASED)
		return;
	if (CTRL && ALT && scan == 0x53) {
		want_restart = 1;		/* at a safe moment */
		return;
	}
	if (!(flags & (KEY_REPEAT | KEY_EXTENDED))) {
		caps ^= scan == 0x3a;
		num ^= scan == 0x45;
		scroll_lock ^= scan == 0x46;
	}
	/* repeats must not pile up: the text would go on after the key is released */
	if (event_mode || (flags & KEY_REPEAT && typed_head != typed_tail))
		return;
	v = key_value(scan, flags & KEY_EXTENDED);
	if (v >= 0 && typed_head - typed_tail < 32)
		typed[typed_head++ % 32] = v;
}

/* the lights: bit 0 Num, 1 Caps, 2 Scroll, as USB wants them */
int key_lights(void) { return num | caps << 1 | scroll_lock << 2; }

/* Ctrl-Alt-Del was pressed; not called while a disk command runs */
void key_restart(void)
{
	if (want_restart)
		restart();
}

/* the shell must get normal keys again */
void program_ended(void)
{
	event_mode = 0;
	event_head = event_tail = 0;
	mouse_reset();
	sound_stop();
}

static int peek_key(void)
{
	int c;

	if (key >= 0)
		return key;
	if (typed_head != typed_tail)
		return key = typed[typed_tail++ % 32];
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
	key_restart();
	screen_idle();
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

/* The next event for a game: bits 0-7 scan code, bit 8 extended, bit 9 released; 0 = none.
   A key from the serial port is released 0.1 s after it is pressed */
static int next_event(void)
{
	static uint64_t release_at;
	static int held;
	int k;

	if (!event_mode) {
		event_mode = 1;
		event_head = event_tail = typed_head = typed_tail = 0;
		held = 0;
	}
	if (held && csr_read(time) > release_at) {
		add_event(held, KEY_RELEASED);
		held = 0;
	}
	if (!held && (k = peek_key()) >= 0) {
		key = second = -1;
		held = k >> 8;
		if (held)
			add_event(held, 0);
		release_at = csr_read(time) + 100 * TIMER_MS;
	}
	return event_head != event_tail ? events[event_tail++ % 64] : 0;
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
	case 0x12:
		f->a0 = (down[0x36] ? 1 : 0) | (down[0x2a] ? 2 : 0) | (CTRL ? 4 : 0) | (ALT ? 8 : 0) | scroll_lock << 4
			| num << 5 | caps << 6;
		break;
	case 0x05:		/* put a key in the buffer */
		if (typed_head - typed_tail < 32) {
			typed[typed_head++ % 32] = f->a2;
			f->a0 &= ~0xfful;
		} else {
			f->a0 |= 1;
		}
		break;
	case 0xf0:		/* new: press and release events */
		f->a0 = next_event();
		if (!f->a0)
			allow_interrupts();
		break;
	case 0xf2:		/* new: is the key with scan code BL (BH=1: extended) down? */
		f->a0 = down[(f->a1 & 0x7f) | (f->a1 >> 8 & 1) << 7];
		break;
	}
}
