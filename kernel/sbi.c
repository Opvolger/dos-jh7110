// SPDX-License-Identifier: GPL-2.0-or-later
#include "kernel.h"

static long sbi(long ext, long fid, long arg0, long arg1, long *value)
{
	register long a0 asm("a0") = arg0;
	register long a1 asm("a1") = arg1;
	register long a6 asm("a6") = fid;
	register long a7 asm("a7") = ext;

	asm volatile("ecall" : "+r"(a0), "+r"(a1) : "r"(a6), "r"(a7) : "memory");
	if (value)
		*value = a1;
	return a0;
}

long sbi_base(long fid)
{
	long v = 0;

	return sbi(0x10, fid, 0, 0, &v) ? -1 : v;
}

void sbi_set_timer(uint64_t when)
{
	sbi(0x54494D45, 0, when, 0, NULL);
}

/*
 * OpenSBI's SRST fails on the VisionFive 2 Lite ("cannot read pmic power register"),
 * so let the JH7110 watchdog reset the chip. It resets at the second timeout.
 */
static void watchdog_reset(void)
{
	volatile uint32_t *crg = (volatile uint32_t *)0x13020000;
	volatile uint32_t *wdt = (volatile uint32_t *)0x13070000;
	uint64_t t;

	crg[122] |= 1u << 31;			/* clocks: WDT_APB, WDT_CORE */
	crg[123] |= 1u << 31;
	crg[0x304 / 4] &= ~(3u << 13);		/* release resets 109 and 110 */
	asm volatile("fence iorw, iorw");
	for (t = csr_read(time); csr_read(time) - t < 4000;)
		;
	wdt[0xc00 / 4] = 0x1acce551;		/* unlock */
	wdt[2] = 0;
	wdt[0] = 2400000;			/* 0.1 s at 24 MHz */
	wdt[3] = 1;
	wdt[2] = 3;				/* count, and reset at the end */
	for (t = csr_read(time); csr_read(time) - t < 4000000;)
		;
}

void reboot(void)
{
	watchdog_reset();
	kprintf("watchdog reset failed, trying SBI\n");
	long err = sbi(0x53525354, 0, 1, 0, NULL);	/* SRST: cold reboot */

	kprintf("reboot failed: SBI error %ld\n", err);
	for (;;)
		asm volatile("wfi");
}
