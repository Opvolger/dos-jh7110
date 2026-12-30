// SPDX-License-Identifier: GPL-2.0-or-later
/* No network: the answers of INT 60h say that there is no packet driver */
#include "kernel.h"

void net_init(const uint8_t *mac) { (void)mac; }
void net_tick(void) { }
void net_stop(void) { }
int net_send(const void *data, unsigned size) { (void)data, (void)size; return -1; }
unsigned net_receive(void *data, unsigned max) { (void)data, (void)max; return 0; }
