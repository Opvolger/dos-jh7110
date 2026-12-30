// SPDX-License-Identifier: GPL-2.0-or-later
/* StarFive JH7110: VisionFive 2 Lite */
#include "kernel.h"
#include "usb.h"
#include "jh7110.h"

void board_init(void) { }

int board_interrupt(unsigned irq)
{
	return irq == USB_IRQ ? usb_interrupt() : irq == SOUND_IRQ ? sound_interrupt() : 0;
}

/*
 * OpenSBI's SRST fails on the VisionFive 2 Lite ("cannot read pmic power register"),
 * so let the JH7110 watchdog reset the chip. It resets at the second timeout.
 */
void board_reset(void)
{
	volatile uint32_t *crg = (volatile uint32_t *)0x13020000;
	volatile uint32_t *wdt = (volatile uint32_t *)0x13070000;
	uint64_t t;

	crg[122] |= 1u << 31;			/* clocks: WDT_APB, WDT_CORE */
	crg[123] |= 1u << 31;
	crg[0x304 / 4] &= ~(3u << 13);		/* release resets 109 and 110 */
	asm volatile("fence iorw, iorw");
	for (t = csr_read(time); csr_read(time) - t < TIMER_MS;)
		;
	wdt[0xc00 / 4] = 0x1acce551;		/* unlock */
	wdt[2] = 0;
	wdt[0] = 2400000;			/* 0.1 s at 24 MHz */
	wdt[3] = 1;
	wdt[2] = 3;				/* count, and reset at the end */
	for (t = csr_read(time); csr_read(time) - t < 1000 * TIMER_MS;)
		;
	kprintf("watchdog reset failed, trying SBI\n");
}
