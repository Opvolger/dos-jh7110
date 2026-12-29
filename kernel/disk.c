// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The drives: A: is the RAM disk; C: and further are the GPT partitions of the NVMe disk with a
 * name that starts with "DOS". Other partitions are never touched.
 */
#include "kernel.h"
#include "riscv.h"

#define DRIVE_C 2
#define MAX_PARTS 6

static struct { uint64_t start, size; } part[MAX_PARTS];
static int parts;
static uint8_t gpt[32 * 512] __attribute__((aligned(8)));	/* the usual 128 entries */

static uint32_t crc32(const uint8_t *p, uint32_t n)
{
	uint32_t c = ~0u;

	while (n--) {
		c ^= *p++;
		for (int i = 0; i < 8; i++)
			c = c >> 1 ^ (c & 1 ? 0xedb88320 : 0);
	}
	return ~c;
}

static void find_partitions(void)
{
	static uint8_t head[512] __attribute__((aligned(8)));
	uint32_t size, crc, n, esize, ecrc;
	uint64_t entries, first, last;

	if (nvme_rw(0, 1, head, 1))
		return;
	size = *(uint32_t *)(head + 12);
	crc = *(uint32_t *)(head + 16);
	*(uint32_t *)(head + 16) = 0;
	if (*(uint64_t *)head != 0x5452415020494645 /* "EFI PART" */ || size < 92 || size > 512
	    || crc32(head, size) != crc)
		goto bad;
	first = *(uint64_t *)(head + 40);
	last = *(uint64_t *)(head + 48);
	entries = *(uint64_t *)(head + 72);
	n = *(uint32_t *)(head + 80);
	esize = *(uint32_t *)(head + 84);
	ecrc = *(uint32_t *)(head + 88);
	if (esize != 128 || n > sizeof(gpt) / 128 || nvme_rw(0, entries, gpt, (n + 3) / 4)
	    || crc32(gpt, n * 128) != ecrc)
		goto bad;
	for (uint32_t i = 0; i < n && parts < MAX_PARTS; i++) {
		uint64_t *e = (uint64_t *)(gpt + 128 * i);
		uint16_t *name = (uint16_t *)&e[7];

		if (!(e[0] | e[1]) || name[0] != 'D' || name[1] != 'O' || name[2] != 'S')
			continue;
		if (e[4] < first || e[5] > last || e[4] > e[5])
			goto bad;
		part[parts].start = e[4];
		part[parts].size = e[5] - e[4] + 1;
		kprintf("%c: is NVMe partition %u, %lu KB\n", 'A' + DRIVE_C + parts, i + 1, part[parts].size / 2);
		parts++;
	}
	if (!parts)
		kprintf("NVMe: no partition with the name DOS\n");
	return;
bad:
	parts = 0;
	kprintf("NVMe: no valid GPT partition table\n");
}

unsigned int disk_init(uint64_t ram_start, uint64_t ram_end)
{
	unsigned int drives = ramdisk_init(ram_start, ram_end) ? 1 : 0;

	if (nvme_init() == 0)
		find_partitions();
	return drives | ((1u << parts) - 1) << DRIVE_C;
}

int disk_rw(int drive, int write, unsigned int lba, void *buf, unsigned int count)
{
	if (drive == 0)
		return ramdisk_rw(write, lba, buf, count);
	drive -= DRIVE_C;
	if (drive < 0 || drive >= parts || lba >= part[drive].size || count > part[drive].size - lba)
		return -1;
	return nvme_rw(write, part[drive].start + lba, buf, count);
}
