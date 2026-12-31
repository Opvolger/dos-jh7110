/* SPDX-License-Identifier: GPL-2.0-or-later */
/* SpacemiT K1: Milk-V Jupiter. See docs/milkv-jupiter.md */
#pragma once
#include <stddef.h>
#include <stdint.h>

/*
 * Devices do not look in the cache, which has lines of 64 bytes. cbo.clean writes a line to the RAM, cbo.flush also
 * forgets it: so before a device reads, and before and after it writes. Older assemblers do not know the names.
 */
static inline void cache_clean(const void *p, size_t n)
{
	for (uint64_t a = (uint64_t)p & ~63ul; a < (uint64_t)p + n; a += 64)
		asm volatile(".insn i 0x0f, 2, x0, %0, 1" :: "r"(a) : "memory");
	asm volatile("fence iorw, iorw" ::: "memory");
}
static inline void dma_flush(const void *p, size_t n)
{
	asm volatile("fence iorw, iorw" ::: "memory");
	for (uint64_t a = (uint64_t)p & ~63ul; a < (uint64_t)p + n; a += 64)
		asm volatile(".insn i 0x0f, 2, x0, %0, 2" :: "r"(a) : "memory");
	asm volatile("fence iorw, iorw" ::: "memory");
}
#define dma_flush dma_flush

#define BOARD_NAME "SpacemiT K1"
#define TIMER_HZ 24000000		/* the time CSR */
#define TIMER_PARTS 8			/* 146 clock interrupts per second, for the sound */
#define SOUND_RATE 48000
#define TIMER_SSTC			/* the timer of the CPU itself: the one of the SBI never gives an interrupt here */
#define MEM_LIMIT 0x70000000ul		/* U-Boot's data is above this, below 2 GB */
#define UART_BASE 0xd4017000ul
#define UART_IRQ 42
#define UART_REG uint32_t		/* registers of 32 bits, 4 bytes apart */
#define UART_IER 0x51			/* Intel XScale: the port on, received, and received less than the FIFO limit */
#define PLIC_BASE 0xe0000000ul
#define PLIC_CONTEXT(hart) (2 * (hart) + 1)
#define PLIC_WORDS 5
#define USB_IRQ 125
#define SD_EMMC				/* drive C: is on the eMMC module, not on the SD card */
#define SD_BASE 0xd4281000
#define SD_KHZ 204800			/* set in board.c */
#define ETHERNET_NODE "ethernet@cac80000"	/* in the device tree, below /soc */
