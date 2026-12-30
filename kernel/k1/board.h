/* SPDX-License-Identifier: GPL-2.0-or-later */
/* SpacemiT K1: Milk-V Jupiter. Not tried on the board; see docs/milkv-jupiter.md */
#pragma once
#define BOARD_NAME "SpacemiT K1"
#define TIMER_HZ 24000000		/* the time CSR */
#define TIMER_PARTS 1
#define MEM_LIMIT 0x70000000ul		/* U-Boot's data is above this, below 2 GB */
#define UART_BASE 0xd4017000ul
#define UART_IRQ 42
#define UART_REG uint32_t		/* registers of 32 bits, 4 bytes apart */
#define UART_IER 0x51			/* Intel XScale: the port on, received, and received less than the FIFO limit */
#define PLIC_BASE 0xe0000000ul
#define PLIC_CONTEXT(hart) (2 * (hart) + 1)
#define PLIC_WORDS 5
#define ETHERNET_NODE ""		/* later: ethernet@cac80000 */
