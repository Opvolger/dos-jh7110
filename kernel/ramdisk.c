// SPDX-License-Identifier: GPL-2.0-or-later
/* Drive A: a disk image that U-Boot loaded into RAM */
#include "kernel.h"
#include "riscv.h"

#define MAX_SECTORS (1u << 21)		/* 1 GB, for the list of changed sectors */

static uint8_t *disk;
static uint32_t sectors;
static uint8_t changed[MAX_SECTORS / 8];

int ramdisk_init(uint64_t start, uint64_t end)
{
	disk = (uint8_t *)start;
	sectors = (end - start) / 512;
	if (sectors > MAX_SECTORS)
		sectors = MAX_SECTORS;
	return sectors != 0;
}

int disk_rw(int unit, int write, unsigned int lba, void *buf, unsigned int count)
{
	if (unit != 0 || lba >= sectors || count > sectors - lba)
		return -1;
	if (!write) {
		memcpy(buf, disk + 512ul * lba, 512ul * count);
		return 0;
	}
	memcpy(disk + 512ul * lba, buf, 512ul * count);
	for (; count; count--, lba++)
		changed[lba / 8] |= 1 << lba % 8;
	return 0;
}

/* For the tests: board-tools/run.py applies this to the image and checks it */
void ramdisk_dump_changes(void)
{
	uint32_t n = 0;

	con_raw = 1;			/* long lines */
	for (uint32_t s = 0; s < sectors; s++) {
		uint32_t sum = 0;
		if (!(changed[s / 8] & 1 << s % 8))
			continue;
		kprintf("SEC %u ", s);
		for (int i = 0; i < 512; i++) {
			kprintf("%02x", disk[512ul * s + i]);
			sum += disk[512ul * s + i];
		}
		kprintf(" %u\n", sum);
		n++;
	}
	kprintf("SEC END %u\n", n);
	con_raw = 0;
}
