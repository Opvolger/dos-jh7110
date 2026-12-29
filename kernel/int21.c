// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * INT 21h. A program sets a7 = 0x21 and does an ecall, with
 *   a0 = AX, a1 = BX, a2 = CX, a3 = DX, a4 = SI, a5 = DI
 * Same function numbers as on x86; pointers (DS:DX etc.) are flat 64-bit addresses.
 * The results come back in the same registers; a6 = flags (bit 0 = carry).
 */
#include "kernel.h"

static int getc_echo(void)
{
	int c = con_getc();

	con_putc(c);
	return c;
}

/* 0Ah: buf[0] = size, buf[1] = length without the CR, text from buf[2] */
static void read_line(uint8_t *buf)
{
	unsigned n = 0;

	if (!buf[0])
		return;
	for (;;) {
		int c = con_getc();
		if (c == '\r') {
			buf[2 + n] = '\r';
			buf[1] = n;
			con_putc('\r');
			return;
		}
		if (c == 8 || c == 127) {
			if (n) {
				n--;
				con_putc(8), con_putc(' '), con_putc(8);
			}
		} else if (c >= ' ' && n + 1 < buf[0]) {
			buf[2 + n++] = c;
			con_putc(c);
		} else {
			con_putc(7);
		}
	}
}

static void set_al(struct frame *f, uint8_t al)
{
	f->a0 = (f->a0 & ~0xffull) | al;
}

static void fail(struct frame *f, unsigned err)
{
	f->a0 = err;
	f->a6 = 1;
}

void int21(struct frame *f)
{
	uint8_t ah = f->a0 >> 8, al = f->a0, dl = f->a3;
	int c;

	f->a6 = 0;
	switch (ah) {
	case 0x00:
		user_exit(0);
	case 0x01:
		set_al(f, getc_echo());
		break;
	case 0x02:
		con_putc(dl);
		set_al(f, dl);
		break;
	case 0x06:
		if (dl != 0xff) {
			con_putc(dl);
			set_al(f, dl);
			break;
		}
		c = con_poll();
		f->a6 = c < 0 ? 0x40 : 0;	/* zero flag: no key */
		set_al(f, c < 0 ? 0 : c);
		break;
	case 0x07:
	case 0x08:
		set_al(f, con_getc());
		break;
	case 0x09:
		for (const char *s = (const char *)f->a3; *s != '$'; s++)
			con_putc(*s);
		set_al(f, '$');
		break;
	case 0x0a:
		read_line((uint8_t *)f->a3);
		break;
	case 0x2c: {				/* time; no RTC yet, so time since boot */
		uint64_t cs = (uint64_t)bios_ticks * 8640000 / TICKS_PER_DAY;
		f->a2 = cs / 360000 << 8 | cs / 6000 % 60;
		f->a3 = cs / 100 % 60 << 8 | cs % 100;
		break;
	}
	case 0x30:				/* version 7.10, OEM FDh = FreeDOS */
		f->a0 = 0x0a07;
		f->a1 = 0xfd00;
		f->a2 = 0;
		break;
	case 0x40:				/* write: only stdout and stderr so far */
		if (f->a1 != 1 && f->a1 != 2) {
			fail(f, 6);
			break;
		}
		for (uint64_t i = 0; i < f->a2; i++)
			con_putc(((const char *)f->a3)[i]);
		f->a0 = f->a2;
		break;
	case 0x4c:
		user_exit(al);
	default:
		fail(f, 1);			/* invalid function */
	}
}
