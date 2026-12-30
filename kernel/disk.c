// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The drives: A: is the RAM disk; C: and further are the partitions of the disk or SD card with a name
 * that starts with "DOS": the name in a GPT partition table, or with an old (MBR) table the volume label
 * of the FAT file system. Other partitions are never written.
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

static void add(unsigned nr, uint64_t start, uint64_t size)
{
	part[parts].start = start;
	part[parts].size = size;
	kprintf("%c: is %s partition %u, %lu KB\n", 'A' + DRIVE_C + parts, storage_name, nr, size / 2);
	parts++;
}

/* The four primary partitions of an old partition table; returns 0 if there is a GPT instead */
static int find_old_partitions(const uint8_t *sector)
{
	static uint8_t boot[512] __attribute__((aligned(8)));
	struct { uint32_t type, start, size; } p[4];

	if (sector[510] != 0x55 || sector[511] != 0xaa)
		return 0;
	for (int i = 0; i < 4; i++) {
		const uint8_t *e = sector + 446 + 16 * i;

		p[i].type = e[4];
		memcpy(&p[i].start, e + 8, 4);
		memcpy(&p[i].size, e + 12, 4);
		if (p[i].type == 0xee)
			return 0;
	}
	for (int i = 0; i < 4 && parts < MAX_PARTS; i++) {
		uint32_t t = p[i].type;
		const uint8_t *label;

		if ((t != 4 && t != 6 && t != 0xb && t != 0xc && t != 0xe) || !p[i].start || !p[i].size ||
		    storage_rw(0, p[i].start, boot, 1) || boot[510] != 0x55 || boot[511] != 0xaa)
			continue;
		label = boot + (boot[22] | boot[23] ? 43 : 71);		/* FAT16 or FAT32 */
		if (label[0] == 'D' && label[1] == 'O' && label[2] == 'S')
			add(i + 1, p[i].start, p[i].size);
	}
	return 1;
}

static void find_partitions(void)
{
	static uint8_t head[512] __attribute__((aligned(8)));
	uint32_t size, crc, n, esize, ecrc;
	uint64_t entries, first, last;

	if (storage_rw(0, 0, head, 1))
		return;
	if (find_old_partitions(head))
		goto out;
	if (storage_rw(0, 1, head, 1))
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
	if (esize != 128 || n > sizeof(gpt) / 128 || storage_rw(0, entries, gpt, (n + 3) / 4)
	    || crc32(gpt, n * 128) != ecrc)
		goto bad;
	for (uint32_t i = 0; i < n && parts < MAX_PARTS; i++) {
		uint64_t *e = (uint64_t *)(gpt + 128 * i);
		uint16_t *name = (uint16_t *)&e[7];

		if (!(e[0] | e[1]) || name[0] != 'D' || name[1] != 'O' || name[2] != 'S')
			continue;
		if (e[4] < first || e[5] > last || e[4] > e[5])
			goto bad;
		add(i + 1, e[4], e[5] - e[4] + 1);
	}
out:
	if (!parts)
		kprintf("%s: no partition with the name DOS\n", storage_name);
	return;
bad:
	parts = 0;
	kprintf("%s: no valid partition table\n", storage_name);
}

unsigned int disk_init(uint64_t ram_start, uint64_t ram_end)
{
	unsigned int drives = ramdisk_init(ram_start, ram_end) ? 1 : 0;

	if (storage_init() == 0)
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
	return storage_rw(write, part[drive].start + lba, buf, count);
}
