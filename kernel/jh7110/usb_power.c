// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The start of the USB controller of the JH7110 (Cadence, with xHCI registers) on the VisionFive 2 Lite.
 * The USB 2.0 PHY follows U-Boot 2026.10, drivers/phy/starfive/phy-jh7110-usb2.c (GPL-2.0+; Copyright (C) 2024
 * StarFive Technology Co., Ltd.).
 */
#include "../xhci/xhci.h"

#define SYSCRG_125M 0x1302017cul
#define SYS_SYSCON 0x13030000ul
#define SYS_PINS 0x13040000ul
#define STGCRG 0x10230000ul
#define STG_SYSCON 0x10240000ul
#define USB2_PHY 0x10200000ul
#define WRAPPER 0x10100000ul
#define XHCI 0x10110000ul

uint64_t usb_power_on(void)
{
	uint64_t otg;
	int i;
	static const uint8_t clocks[] = { 0x10, 0x14, 0x04, 0x0c, 0x08, 0x18 };

	debug("pins, clocks (125 MHz divider %x)\n", rd(SYSCRG_125M));
	/* GPIO62 low: the wires go to the hub, not to the USB-C plug. GPIO26 high: 5 V on. */
	change(SYS_PINS + 0x7c, 0x7f << 16, 0);
	change(SYS_PINS + 0x3c, 0x3f << 16, 0);
	change(SYS_PINS + 0x58, 0x7f << 16, 1 << 16);
	change(SYS_PINS + 0x18, 0x3f << 16, 0);
	change(STG_SYSCON + 4, 0xff << 16, 0xda << 16);		/* host, PLL on */
	for (i = 0; i < (int)sizeof(clocks); i++)
		change(STGCRG + clocks[i], 0, 1u << 31);
	change(STGCRG + 0x74, 0, 0x780);			/* U-Boot has done this already */
	for (uint64_t t = now(); !passed(t, 1);)
		;
	change(STGCRG + 0x74, 0x780, 0);
	if (expect(STGCRG + 0x78, 0x780, 0x780, 10, "reset"))
		return 0;
	debug("PHY\n");
	change(USB2_PHY, 0, 1 << 1);
	change(USB2_PHY + 4, 0, 1 << 4);			/* keep-alive for low speed devices */
#ifdef USB3_PHY
	/* what U-Boot does; only needed when the controller does not start without it */
	wr(0x10210028, 0x91);
	wr(0x10210080, 0x0c);
	change(STG_SYSCON + 0x148, 3 << 20, 1 << 20);
	change(STG_SYSCON + 0x1f4, 3 << 2, 1 << 4);
	change(0x1021007c, 0, 1 << 4);
	change(SYS_SYSCON + 0x18, 1 << 17, 0);
#else
	change(SYS_SYSCON + 0x18, 0, 1 << 17);			/* USB 2.0 only */
#endif
	debug("wrapper\n");
	otg = rd(WRAPPER) ? WRAPPER + 0x10 : WRAPPER;		/* two versions of the registers */
	wr(WRAPPER + 0x40, 1);
	if (expect(otg + 4, 1 << 11 | 7 << 12, 2 << 12, 100, "host mode"))
		return 0;
	wr(otg, 0x0a);						/* give the bus to the host */
	return expect(otg + 4, 1 << 26, 1 << 26, 100, "xHCI start") ? 0 : XHCI;
}
