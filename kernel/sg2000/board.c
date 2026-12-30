// SPDX-License-Identifier: GPL-2.0-or-later
/* Sophgo SG2000: Milk-V Duo S */
#include "sg2000.h"

void board_init(void) { }

int board_interrupt(unsigned irq) { return irq == USB_IRQ ? usb_interrupt() : 0; }

/*
 * The C906 is older than the standard cache instructions, so these are T-Head's own (Linux:
 * arch/riscv/errata/thead). a0 = physical address; th.sync.s waits until they are ready.
 */
void cache_clean(const void *p, uint64_t len)
{
	register uint64_t a asm("a0") = (uint64_t)p & ~(LINE - 1ul);

	mb();
	for (uint64_t end = (uint64_t)p + len; a < end; a += LINE)
		asm volatile(".long 0x0295000b" :: "r"(a) : "memory");	/* th.dcache.cpa a0 */
	asm volatile(".long 0x0190000b" ::: "memory");			/* th.sync.s */
}

void cache_flush(const void *p, uint64_t len)
{
	register uint64_t a asm("a0") = (uint64_t)p & ~(LINE - 1ul);

	mb();
	for (uint64_t end = (uint64_t)p + len; a < end; a += LINE)
		asm volatile(".long 0x02b5000b" :: "r"(a) : "memory");	/* th.dcache.cipa a0 */
	asm volatile(".long 0x0190000b" ::: "memory");
}

/* A warm reset by the power control of the chip, as "reset" of Milk-V's U-Boot does it */
void board_reset(void)
{
	uint64_t t = csr_read(time);

	REG32(0x050260cc) = 1;			/* allow it */
	while (!(REG32(0x050260cc) & 1) && csr_read(time) - t < 100 * TIMER_MS)
		;
	REG32(0x05025004) = 0xab18;		/* unlock */
	mb();
	REG32(0x05025008) |= 0xffff0800 | 1 << 4;
	mb();
	for (t = csr_read(time); csr_read(time) - t < 1000 * TIMER_MS;)
		;
	kprintf("reset failed, trying SBI\n");
}
