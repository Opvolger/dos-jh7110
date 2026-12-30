// SPDX-License-Identifier: GPL-2.0-or-later
/* SpacemiT K1: Milk-V Jupiter */
#include "k1.h"

void board_init(void) { }
int board_interrupt(unsigned irq) { return irq == USB_IRQ ? usb_interrupt() : 0; }

static void set_bits(uint64_t a, uint32_t clear, uint32_t set) { REG(a) = (REG(a) & ~clear) | set; }

/* the clock and the special registers of the eMMC controller, like sdhci-of-k1.c of Linux 7.3 */
int sd_power_on(void)
{
	const uint64_t clock = APMU + 0xe0;

	set_bits(APMU + 0x54, 0, 1 << 3 | 1 << 0);	/* the bus of the three SD controllers */
	set_bits(clock, 7 << 8 | 7 << 5 | 1 << 1, 1 << 8 | 0 << 5 | 1 << 4);	/* 409.6 MHz / 2; reset */
	set_bits(clock, 0, 1 << 11);			/* use the new clock; the bit goes away */
	for (int i = 0; i < 1000 && REG(clock) & 1 << 11; i++)
		delay_us(10);
	set_bits(clock, 0, 1 << 1);
	delay_us(10);
	*(volatile uint8_t *)(SD_BASE + 0x2f) = 1;	/* reset, all of it */
	for (int i = 0; *(volatile uint8_t *)(SD_BASE + 0x2f) & 1; i++) {
		if (i == 1000) {
			kprintf("eMMC: the controller does not reset\n");
			return -1;
		}
		delay_us(100);
	}
	set_bits(SD_BASE + 0x160, 0, 3);		/* PHY on */
	set_bits(SD_BASE + 0x178, 7, 1 << 5 | 4);
	set_bits(SD_BASE + 0x114, 0, 1 << 12);		/* a chip, not a card */
	set_bits(SD_BASE + 0x10c, 0, 1 << 6);
	set_bits(SD_BASE + 0x11c, 0, 1 << 30);		/* TX clock for the slower speeds */
	return 0;
}

static void wdt_write(unsigned reg, uint32_t v)
{
	REG(0xd40800b0) = 0xbaba;		/* before each write */
	REG(0xd40800b4) = 0xeb10;
	REG(0xd4080000 + reg) = v;
}

/* the SBI of the board has no cold reboot, so the watchdog of the chip does it */
void board_reset(void)
{
	REG(MPMU + 0x200) = 7;			/* clock on, in reset */
	delay_us(10);
	REG(MPMU + 0x200) = 3;
	delay_us(10);
	wdt_write(0xc0, 0);			/* status */
	wdt_write(0xbc, 1);			/* time, 1/256 s */
	wdt_write(0xb8, 3);			/* on, and reset at the end */
	wdt_write(0xc8, 1);			/* start at 0 */
	REG(MPMU + 0x1020) |= 1 << 4;		/* the watchdog can reset the chip */
	delay_us(1000000);
	kprintf("watchdog reset failed, trying SBI\n");
}
