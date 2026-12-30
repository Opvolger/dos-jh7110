// SPDX-License-Identifier: GPL-2.0-or-later
/* SpacemiT K1: Milk-V Jupiter */
#include "kernel.h"

void board_init(void) { }
int board_interrupt(unsigned irq) { return (void)irq, 0; }
void board_reset(void) { }		/* SBI does it */
