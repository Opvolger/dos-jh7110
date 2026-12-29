// SPDX-License-Identifier: GPL-2.0-or-later
#include "kernel.h"

#define TICK 219701		/* 4 MHz time base / 18.2065 Hz */

volatile uint32_t bios_ticks;
static uint64_t next_tick;

void timer_init(void)
{
	next_tick = csr_read(time) + TICK;
	sbi_set_timer(next_tick);
	csr_set(sie, SIE_STIE);
}

static const char *const causes[] = {
	"instruction misaligned", "instruction access fault", "illegal instruction",
	"breakpoint", "load misaligned", "load access fault", "store misaligned",
	"store access fault", "INT call", "supervisor call",
};

void trap(struct frame *f)
{
	int from_user = !(f->sstatus & SSTATUS_SPP);

	if (f->scause == (1ull << 63 | 5)) {
		if (++bios_ticks >= TICKS_PER_DAY)
			bios_ticks = 0;
		next_tick += TICK;
		sbi_set_timer(next_tick);
		return;
	}
	if (f->scause == 8) {		/* ecall from a program: a7 = interrupt number */
		f->sepc += 4;
		if (f->a7 == 0x21) {
			int21(f);
			return;
		}
		if (f->a7 == 0x20)
			user_exit(0);
		kprintf("\nUnsupported INT %02lxh\n", f->a7);
		user_exit(255);
	}

	kprintf("\n%s: %s (scause %lx) at %lx, address %lx\n",
		from_user ? "Program error" : "KERNEL PANIC",
		f->scause < sizeof(causes) / sizeof(*causes) ? causes[f->scause] : "trap",
		f->scause, f->sepc, f->stval);
	kprintf("ra %lx sp %lx a0 %lx a1 %lx a2 %lx a3 %lx a7 %lx\n",
		f->ra, f->sp, f->a0, f->a1, f->a2, f->a3, f->a7);
	if (from_user)
		user_exit(255);
	kprintf("Press a key to reboot\n");
	while (con_poll() < 0)
		;
	reboot();
}
