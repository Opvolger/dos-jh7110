/* SPDX-License-Identifier: GPL-2.0-or-later */
/* The "virt" machine of QEMU: only a serial port and the RAM disk, to test DOS without a board */
#pragma once
#define BOARD_NAME "QEMU virt"
#define TIMER_HZ 10000000
#define TIMER_PARTS 1
#define MEM_LIMIT (~0ul)
#define UART_BASE 0x10000000ul
#define UART_IRQ 10
#define UART_REG uint8_t		/* a real 16550 */
#define UART_IER 1
#define PLIC_BASE 0x0c000000ul
#define PLIC_CONTEXT(hart) (2 * (hart) + 1)
#define PLIC_WORDS 3
#define ETHERNET_NODE ""
