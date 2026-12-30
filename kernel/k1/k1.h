/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include "kernel.h"

#define REG(a) (*(volatile uint32_t *)(uint64_t)(a))
#define MPMU 0xd4050000		/* the main power unit: clock and reset of the watchdog */
#define APMU 0xd4282800		/* the power unit of the CPU side: clocks, resets and power switches */

static inline void delay_us(unsigned us)
{
	for (uint64_t t = csr_read(time); csr_read(time) - t < us * TIMER_US;)
		;
}

static inline void delay_ms(unsigned ms) { delay_us(ms * 1000); }

/* output n of the pins, which U-Boot has already connected to the GPIO unit */
static inline void gpio_out(int n, int high)
{
	uint64_t bank = 0xd4019000 + (n < 96 ? n / 32 * 4 : 0x100);

	REG(bank + (high ? 0x18 : 0x24)) = 1u << n % 32;
	REG(bank + 0x54) = 1u << n % 32;	/* it is an output */
}

int usb_interrupt(void);
