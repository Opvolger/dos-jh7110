// SPDX-License-Identifier: GPL-2.0-or-later
/* Serial console: DesignWare 8250, already set to 115200n8 by U-Boot */
#include "kernel.h"

#define UART ((volatile uint32_t *)0x10000000)
enum { RBR = 0, THR = 0, IER = 1, LSR = 5 };

static void uart_put(int c)
{
	while (!(UART[LSR] & 0x20))
		;
	UART[THR] = c;
}

void con_putc(int c)
{
	uart_put(c & 0xff);
}

int con_poll(void)
{
	return UART[LSR] & 1 ? (int)(UART[RBR] & 0xff) : -1;
}

int con_getc(void)
{
	int c;

	/* Busy polling: a wfi would only wake up on the 55 ms tick and overrun the FIFO */
	csr_set(sstatus, SSTATUS_SIE);
	while ((c = con_poll()) < 0)
		;
	csr_clear(sstatus, SSTATUS_SIE);
	return c;
}

static void put_num(uint64_t v, unsigned base, int width, char pad)
{
	char b[24];
	int n = 0;

	do {
		b[n++] = "0123456789abcdef"[v % base];
		v /= base;
	} while (v);
	while (width-- > n)
		con_putc(pad);
	while (n)
		con_putc(b[--n]);
}

/* %c %s %d %u %x %%, with l, 0 and a width; \n becomes CR LF */
void kprintf(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	for (; *fmt; fmt++) {
		if (*fmt != '%') {
			if (*fmt == '\n')
				con_putc('\r');
			con_putc(*fmt);
			continue;
		}
		char pad = ' ';
		int width = 0, lng = 0;
		if (*++fmt == '0')
			pad = '0', fmt++;
		while (*fmt >= '0' && *fmt <= '9')
			width = width * 10 + *fmt++ - '0';
		while (*fmt == 'l')
			lng = 1, fmt++;
		if (*fmt == 'c') {
			con_putc(va_arg(ap, int));
		} else if (*fmt == 's') {
			for (const char *s = va_arg(ap, const char *); *s; s++)
				con_putc(*s);
		} else if (*fmt == 'd') {
			long v = lng ? va_arg(ap, long) : va_arg(ap, int);
			if (v < 0)
				con_putc('-');
			put_num(v < 0 ? -(uint64_t)v : (uint64_t)v, 10, width, pad);
		} else if (*fmt == 'u' || *fmt == 'x') {
			uint64_t v = lng ? va_arg(ap, uint64_t) : va_arg(ap, unsigned);
			put_num(v, *fmt == 'x' ? 16 : 10, width, pad);
		} else {
			con_putc(*fmt);
		}
	}
	va_end(ap);
}
