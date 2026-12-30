/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Between the xHCI driver and the part of the board that switches the controller on */
#pragma once
#include "usb.h"

#ifdef USB_HOST_TEST
uint32_t rd(uint64_t addr);
void wr(uint64_t addr, uint32_t v);
uint64_t now(void);
#define mb() __sync_synchronize()
#else
static inline uint32_t rd(uint64_t addr) { return *(volatile uint32_t *)addr; }
static inline void wr(uint64_t addr, uint32_t v) { *(volatile uint32_t *)addr = v; }
static inline uint64_t now(void) { return csr_read(time); }
#define mb() asm volatile("fence iorw, iorw" ::: "memory")
#endif

#ifdef USB_DEBUG
#define debug(...) kprintf("USB: " __VA_ARGS__)
#else
#define debug(...) do { if (0) kprintf(__VA_ARGS__); } while (0)
#endif

static inline int passed(uint64_t since, unsigned int ms) { return now() - since >= (uint64_t)ms * TIMER_MS; }
static inline void change(uint64_t addr, uint32_t clear, uint32_t set) { wr(addr, (rd(addr) & ~clear) | set); }

/* wait in usb_init; returns 0 if ok */
static inline int expect(uint64_t addr, uint32_t mask, uint32_t value, unsigned int ms, const char *what)
{
	uint32_t v;

	for (uint64_t t = now(); ((v = rd(addr)) & mask) != value;)
		if (passed(t, ms)) {
			kprintf("USB: %s failed (%lx = %x)\n", what, addr, v);
			return -1;
		}
	return 0;
}

uint64_t usb_power_on(void);		/* returns the address of the xHCI registers, or 0 if it fails */
