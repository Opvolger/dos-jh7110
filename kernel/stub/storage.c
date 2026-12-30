// SPDX-License-Identifier: GPL-2.0-or-later
#include "kernel.h"

const char storage_name[] = "Disk";
int storage_init(void) { return -1; }
int storage_rw(int write, uint64_t lba, void *buf, uint32_t count) { return (void)write, (void)lba, (void)buf, (void)count, -1; }
void storage_stop(void) { }
