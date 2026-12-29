// SPDX-License-Identifier: GPL-2.0-or-later
#include "util.h"

/* A crashing program, with a file still open, must not take DOS down */
int main(void)
{
	long h = dcreat("CRASH.TXT");

	dwrite(h, "data", 4);
	asm volatile("csrr t0, sstatus" ::: "t0");
	return 0;
}
