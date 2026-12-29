// SPDX-License-Identifier: GPL-2.0-or-later
/* Serial console: DesignWare 8250, already set to 115200n8 by U-Boot */
#include "kernel.h"

#define UART ((volatile uint32_t *)0x10000000)
enum { RBR = 0, THR = 0, IER = 1, IIR = 2, LSR = 5, USR = 31 };

/*
 * Received bytes go to a buffer on an interrupt, so that keys pressed while a program is
 * busy are not lost.
 */
#define PLIC 0x0c000000ul
#define UART0_IRQ 32
static uint32_t *claim;			/* PLIC register of this hart */
static uint8_t ring[4096];
static unsigned head, tail;

static void receive(void)
{
	while (UART[LSR] & 1) {
		uint8_t c = UART[RBR];
		if (head - tail < sizeof(ring))
			ring[head++ % sizeof(ring)] = c;
	}
}

/* called with interrupts off */
void uart_put(int c)
{
	while (!(UART[LSR] & 0x20))
		receive();
	UART[THR] = c;
}

void uart_init(uint64_t hart)
{
	uint64_t context = 2 * hart;	/* S-mode of harts 1..4; hart 0 is another core */

	*(volatile uint32_t *)(PLIC + 4 * UART0_IRQ) = 1;	/* priority */
	*(volatile uint32_t *)(PLIC + 0x2000 + 0x80 * context + UART0_IRQ / 32 * 4) =
		1u << UART0_IRQ % 32;
	*(volatile uint32_t *)(PLIC + 0x200000 + 0x1000 * context) = 0;	/* threshold */
	claim = (uint32_t *)(PLIC + 0x200004 + 0x1000 * context);
	UART[IER] = 1;
	csr_set(sie, SIE_SEIE);
}

void uart_interrupt(void)
{
	static unsigned useless;
	uint32_t irq = *(volatile uint32_t *)claim;
	unsigned why = UART[IIR] & 15, before = head;

	/* quirks of the DesignWare UART: "busy", and a receive timeout without data */
	if (why == 7)
		(void)UART[USR];
	else if (why == 12 && !(UART[LSR] & 1))
		(void)UART[RBR];
	receive();
	if (irq)
		*(volatile uint32_t *)claim = irq;
	useless = head == before ? useless + 1 : 0;
	if (useless == 10000) {		/* never hang on this: go on without interrupts */
		UART[IER] = 0;
		csr_clear(sie, SIE_SEIE);
		kprintf("Serial interrupt %u does not stop (IIR %u), polling\n", irq, why);
	}
}

int uart_get(void)
{
	uint64_t on = csr_read(sstatus) & SSTATUS_SIE;
	int c = -1;

	csr_clear(sstatus, SSTATUS_SIE);
	receive();
	if (head != tail)
		c = ring[tail++ % sizeof(ring)];
	csr_set(sstatus, on);
	return c;
}

/* Tables of raw data do not go through the screen of 80 columns */
int con_raw;
static void kput(int c)
{
	if (con_raw)
		uart_put(c);
	else
		con_putc(c);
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
		kput(pad);
	while (n)
		kput(b[--n]);
}

/* %c %s %d %u %x %%, with l, 0 and a width; \n becomes CR LF */
void kprintf(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	for (; *fmt; fmt++) {
		if (*fmt != '%') {
			if (*fmt == '\n')
				kput('\r');
			kput(*fmt);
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
			kput(va_arg(ap, int));
		} else if (*fmt == 's') {
			for (const char *s = va_arg(ap, const char *); *s; s++)
				kput(*s);
		} else if (*fmt == 'd') {
			long v = lng ? va_arg(ap, long) : va_arg(ap, int);
			if (v < 0)
				kput('-');
			put_num(v < 0 ? -(uint64_t)v : (uint64_t)v, 10, width, pad);
		} else if (*fmt == 'u' || *fmt == 'x') {
			uint64_t v = lng ? va_arg(ap, uint64_t) : va_arg(ap, unsigned);
			put_num(v, *fmt == 'x' ? 16 : 10, width, pad);
		} else {
			kput(*fmt);
		}
	}
	va_end(ap);
}
