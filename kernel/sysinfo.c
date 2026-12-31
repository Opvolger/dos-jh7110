// SPDX-License-Identifier: GPL-2.0-or-later
/* INT 15h AH=F0h: what a program in U-mode cannot find out itself about the CPU and the board */
#include "kernel.h"

struct sysinfo sysinfo = { .soc = BOARD_NAME };

void sysinfo_init(uint64_t hart, const struct bootinfo *bi)
{
	sysinfo.hart = hart;
	sysinfo.memory = bi->mem_size;
	sysinfo_copy(sysinfo.model, bi->model, sizeof(sysinfo.model));
	sysinfo.sbi_name = sbi_base(1), sysinfo.sbi_version = sbi_base(2);
	sysinfo.mvendorid = sbi_base(4), sysinfo.marchid = sbi_base(5), sysinfo.mimpid = sbi_base(6);
}

void sysinfo_copy(char *d, const char *s, size_t size)
{
	while (--size && *s)
		*d++ = *s++;
	*d = 0;
}

/* The cycle counter, or 0: the firmware can forbid it, and then this is an illegal instruction. That goes to
   the next line instead of to trap_entry. Only with interrupts off */
static uint64_t cycles(void)
{
	uint64_t v = 0, t;

	asm volatile("la %1, 1f\n"
		     "	csrrw %1, stvec, %1\n"
		     "	csrr %0, cycle\n"
		     "	.balign 4\n"
		     "1:	csrw stvec, %1" : "+r"(v), "=&r"(t) :: "memory");
	return v;
}

/* cycles per second, measured in 2 ms; 0 if there is no counter */
static uint64_t measure(void)
{
	uint64_t t = csr_read(time), c = cycles(), end;

	do
		end = csr_read(time);
	while (end - t < 2 * TIMER_MS);
	return (cycles() - c) * TIMER_HZ / (end - t);
}

/* copies at most CX bytes to DI; CX = the size of everything */
void sysinfo_get(struct frame *f)
{
	size_t n = f->a2 & 0xffff;

	sysinfo.hz = measure();
	memcpy((void *)f->a5, &sysinfo, n < sizeof(sysinfo) ? n : sizeof(sysinfo));
	f->a0 = 0, f->a2 = sizeof(sysinfo), f->a6 = 0;
}
