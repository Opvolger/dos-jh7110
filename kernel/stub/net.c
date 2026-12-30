// SPDX-License-Identifier: GPL-2.0-or-later
/* No network: the answers of INT 60h say that there is no packet driver */
#include "kernel.h"

void net_init(const uint8_t *mac) { (void)mac; }
void net_tick(void) { }
void net_stop(void) { }
void int60(struct frame *f) { f->a3 = 11 << 8, f->a6 = 1; }
