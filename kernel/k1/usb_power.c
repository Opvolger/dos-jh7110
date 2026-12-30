// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The start of the USB 3.0 controller of the K1 (DesignWare DWC3, with xHCI registers) and of the hub on the
 * Milk-V Jupiter that has all the USB-A plugs behind it. Only USB 2.0 is used.
 * The register values of the PHY are those of Linux 7.3, drivers/phy/spacemit/phy-k1-usb2.c.
 */
#include "../xhci/xhci.h"
#include "k1.h"

#define XHCI 0xc0a00000ul
#define USB2_PHY 0xc0a30000ul

uint64_t usb_power_on(void)
{
	/* the hub: power, reset, and 5 V for the plugs */
	gpio_out(124, 0);
	gpio_out(123, 1);
	gpio_out(97, 1);

	debug("clock and resets %x\n", rd(APMU + 0x5c));
	change(APMU + 0x5c, 7 << 9, 0);
	delay_us(10);
	change(APMU + 0x5c, 0, 7 << 9);
	change(APMU + 0x5c, 0, 1 << 8);
	delay_us(200);

	debug("PHY %x\n", rd(USB2_PHY + 4));
	wr(USB2_PHY + 0x98, 0xbec4);			/* PLL for 24 MHz */
	if (expect(USB2_PHY + 4, 1, 1, 50, "PHY"))
		return 0;
	wr(USB2_PHY + 4, 0x60ef);			/* clocks on, out of reset */
	wr(USB2_PHY + 0x34, 0x1c);
	change(USB2_PHY + 0x10, 0, 1 << 2);

	debug("DWC3 %x\n", rd(XHCI + 0xc120));
	if (rd(XHCI + 0xc120) >> 16 != 0x5533 && rd(XHCI + 0xc120) >> 16 != 0x3331) {
		kprintf("USB: unknown controller (%x)\n", rd(XHCI + 0xc120));
		return 0;
	}
	change(XHCI + 0xc110, 3 << 12, 1 << 12);	/* GCTL: host */
	/* GUSB2PHYCFG: 8 bits wide, turn around 9; no sleep and suspend of the PHY */
	change(XHCI + 0xc200, 15 << 10 | 1 << 8 | 1 << 6 | 1 << 3, 9 << 10);
	change(XHCI + 0xc2c0, 1 << 17, 0);		/* GUSB3PIPECTL: no suspend */
	delay_ms(10);
	gpio_out(124, 1);
	delay_ms(100);					/* the hub starts */
	return XHCI;
}
