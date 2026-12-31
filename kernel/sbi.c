// SPDX-License-Identifier: GPL-2.0-or-later
#include "kernel.h"

static long sbi(long ext, long fid, long arg0, long arg1, long *value)
{
	register long a0 asm("a0") = arg0;
	register long a1 asm("a1") = arg1;
	register long a6 asm("a6") = fid;
	register long a7 asm("a7") = ext;

	asm volatile("ecall" : "+r"(a0), "+r"(a1) : "r"(a6), "r"(a7) : "memory");
	if (value)
		*value = a1;
	return a0;
}

long sbi_base(long fid)
{
	long v = 0;

	return sbi(0x10, fid, 0, 0, &v) ? -1 : v;
}

void sbi_set_timer(uint64_t when)
{
#ifdef TIMER_SSTC
	asm volatile("csrw 0x14d, %0" :: "r"(when));	/* stimecmp; older assemblers do not know the name */
#else
	sbi(0x54494D45, 0, when, 0, NULL);
#endif
}

void reboot(void)
{
	board_reset();
	long err = sbi(0x53525354, 0, 1, 0, NULL);	/* SRST: cold reboot */

	kprintf("reboot failed: SBI error %ld\n", err);
	for (;;)
		asm volatile("wfi");
}
