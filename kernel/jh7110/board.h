/* SPDX-License-Identifier: GPL-2.0-or-later */
/* StarFive JH7110: VisionFive 2 Lite */
#pragma once
#define BOARD_NAME "JH7110"
#define TIMER_HZ 4000000		/* the time CSR */
#define TIMER_PARTS 1			/* clock interrupts in one DOS tick of 18.2 Hz */
#define MEM_LIMIT 0xc0000000ul		/* U-Boot's data is above this */
#define UART_BASE 0x10000000ul
#define UART_IRQ 32
#define UART_REG uint32_t		/* registers of 32 bits, 4 bytes apart */
#define UART_IER 1			/* interrupt when something is received */
#define PLIC_BASE 0x0c000000ul
#define PLIC_CONTEXT(hart) (2 * (hart))	/* S-mode of harts 1..4; hart 0 is another core */
#define PLIC_WORDS 5
#define USB_IRQ 100
#define ETHERNET_NODE "ethernet@16030000"	/* in the device tree, below /soc */
