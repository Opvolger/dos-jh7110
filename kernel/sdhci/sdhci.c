// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * An SD card, or an eMMC chip (SD_EMMC in board.h): SDHCI, from the specifications of the SD Association and JEDEC.
 * The CPU copies the data itself: no DMA, so nothing to do for the cache. U-Boot has set up the pins; the card
 * is started again here, because U-Boot does not tell how it left it.
 * From board.h: SD_BASE, the registers; SD_KHZ, the clock of the controller; SD_POLL, called while we wait.
 */
#include "kernel.h"

#define SD SD_BASE
#define SOURCE_KHZ SD_KHZ
#define REG32(a) (*(volatile uint32_t *)(uint64_t)(a))
#define REG16(a) (*(volatile uint16_t *)(uint64_t)(a))
#define REG8(a) (*(volatile uint8_t *)(uint64_t)(a))
#define mb() asm volatile("fence iorw, iorw" ::: "memory")
#ifndef SD_POLL
#define SD_POLL() ((void)0)
#endif
#ifdef SD_EMMC
#define NAME "eMMC"
int sd_power_on(void);			/* of the board: clocks and the controller; returns 0 if ok */
#else
#define NAME "SD card"
#endif

const char storage_name[] = NAME;
static int ready, by_block;		/* large cards (SDHC) count in blocks, small ones in bytes */
static uint32_t rca;

enum { R0 = 0, R1 = 0x1a, R1B = 0x1b, R2 = 0x09, R3 = 0x02, R6 = 0x1a, DATA = 0x20 };

static int wait_int(uint32_t bits, unsigned ms)
{
	uint64_t t = csr_read(time);

	for (;;) {
		uint32_t v = REG32(SD + 0x30);

		if (v & 0xffff8000)
			return -1;
		if (v & bits) {
			REG32(SD + 0x30) = bits;
			return 0;
		}
		if (csr_read(time) - t > ms * TIMER_MS)
			return -1;
		SD_POLL();
	}
}

/* after an error: reset the command and data parts, not the timing */
static void recover(void)
{
	REG8(SD + 0x2f) = 6;
	for (uint64_t t = csr_read(time); REG8(SD + 0x2f) & 6 && csr_read(time) - t < 100 * TIMER_MS;)
		;
	REG32(SD + 0x30) = ~0u;
}

/* mode: the transfer mode register, for commands with data */
static int command(int nr, uint32_t arg, int flags, uint32_t mode)
{
	uint32_t busy = flags & DATA || (flags & 3) == 3 ? 3 : 1;

	for (uint64_t t = csr_read(time); REG32(SD + 0x24) & busy; SD_POLL())
		if (csr_read(time) - t > 1000 * TIMER_MS) {
			recover();
			return -1;
		}
	REG32(SD + 0x30) = ~0u;
	REG32(SD + 0x08) = arg;
	mb();
	REG32(SD + 0x0c) = (uint32_t)(nr << 8 | flags) << 16 | mode;
	if (wait_int(1, 100) || ((flags & 3) == 3 && !(flags & DATA) && wait_int(2, 1000))) {
		recover();
		return -1;
	}
	return 0;
}

#ifndef SD_EMMC
static int app_command(int nr, uint32_t arg, int flags)
{
	return command(55, rca, R1, 0) || command(nr, arg, flags, 0) ? -1 : 0;
}
#endif

/* sectors in or out, 512 bytes each unless it is a small one */
static int data(int nr, uint32_t arg, int write, uint8_t *p, unsigned size, unsigned count)
{
	uint32_t word[128];

	REG32(SD + 0x04) = count << 16 | size;
	/* count the blocks, and stop the card with command 12 when there is more than one */
	if (command(nr, arg, R1 | DATA, (write ? 0 : 1 << 4) | (count > 1 ? 1 << 5 | 1 << 2 | 1 << 1 : 0)))
		return -1;
	for (; count--; p += size) {
		SD_POLL();
		if (wait_int(write ? 1 << 4 : 1 << 5, 1000))
			goto bad;
		if (write)
			memcpy(word, p, size);
		for (unsigned i = 0; i < size / 4; i++)
			if (write)
				REG32(SD + 0x20) = word[i];
			else
				word[i] = REG32(SD + 0x20);
		if (!write)
			memcpy(p, word, size);
	}
	if (!wait_int(2, 2000))
		return 0;
bad:
	recover();
	return -1;
}

/* the slowest that is not faster than khz */
static int set_clock(uint32_t khz)
{
	uint32_t div = (SOURCE_KHZ + 2 * khz - 1) / (2 * khz);

	if (div > 1023)
		div = 1023;
	REG16(SD + 0x2c) &= ~4;
	REG16(SD + 0x2c) = (div & 0xff) << 8 | div >> 8 << 6 | 1;
	for (uint64_t t = csr_read(time); !(REG16(SD + 0x2c) & 2);)
		if (csr_read(time) - t > 100 * TIMER_MS)
			return -1;
	REG16(SD + 0x2c) |= 4;
	for (uint64_t t = csr_read(time); csr_read(time) - t < 2 * TIMER_MS;)
		;
	return SOURCE_KHZ / (2 * div);
}

#ifdef SD_EMMC
/* write a byte of the configuration of the chip; it is busy after that */
static int emmc_switch(int nr, int value)
{
	if (command(6, 3 << 24 | nr << 16 | value << 8, R1B, 0) || command(13, rca, R1, 0))
		return -1;
	return REG32(SD + 0x10) & 1 << 7 ? -1 : 0;
}

int storage_init(void)
{
	uint32_t ocr;
	uint64_t t;
	int khz;

	if (sd_power_on())
		return -1;
	REG32(SD + 0x34) = 0xffffffff & ~(1u << 8);	/* show everything in the status register, */
	REG32(SD + 0x38) = 0;				/* but no interrupts */
	REG8(SD + 0x2e) = 14;
	REG8(SD + 0x29) = 0x0f;				/* power */
	recover();
	if (set_clock(400) < 0)
		goto bad;
	command(0, 0, R0, 0);
	t = csr_read(time);
	do {						/* the voltages, and that we count in blocks */
		if (command(1, 0x40ff8080, R3, 0) || csr_read(time) - t > 1500 * TIMER_MS)
			goto bad;
		ocr = REG32(SD + 0x10);
	} while (!(ocr >> 31));
	by_block = ocr >> 30 & 1;
	rca = 1 << 16;
	if (command(2, 0, R2, 0) || command(3, rca, R1, 0) || command(7, rca, R1B, 0) || command(16, 512, R1, 0))
		goto bad;
	if (emmc_switch(183, 2))			/* 8 wires */
		goto bad;
	REG8(SD + 0x28) |= 1 << 5;
	khz = 25000;
	if (!emmc_switch(185, 1)) {
		REG8(SD + 0x28) |= 4;			/* high speed */
		khz = 52000;
	}
	khz = set_clock(khz);
	if (khz < 0)
		goto bad;
	ready = 1;
	kprintf(NAME ": 8 wires, %d kHz\n", khz);
	return 0;
bad:
	kprintf(NAME ": does not start (state %x, answer %x)\n", REG32(SD + 0x24), REG32(SD + 0x10));
	return -1;
}
#else
int storage_init(void)
{
	static uint8_t status[64];
	uint32_t old = REG16(SD + 0x2c), v2, ocr;
	uint64_t t;
	int khz;

	if (!(REG32(SD + 0x24) & 1 << 16)) {
		kprintf("SD card: no card\n");
		return -1;
	}
	REG32(SD + 0x34) = 0xffffffff & ~(1u << 8);	/* show everything in the status register, */
	REG32(SD + 0x38) = 0;				/* but no interrupts */
	REG8(SD + 0x2e) = 14;
	REG8(SD + 0x28) &= ~0x3e;			/* 1 wire, normal speed, no DMA */
	REG8(SD + 0x29) |= 1;				/* power; U-Boot has chosen the voltage */
	recover();
	if (set_clock(400) < 0)
		goto bad;

	rca = 0;
	command(0, 0, R0, 0);
	v2 = command(8, 0x1aa, R1, 0) == 0 && (REG32(SD + 0x10) & 0xfff) == 0x1aa;
	t = csr_read(time);
	do {
		if (app_command(41, 0x300000 | (v2 ? 1u << 30 : 0), R3) || csr_read(time) - t > 1500 * TIMER_MS)
			goto bad;
		ocr = REG32(SD + 0x10);
	} while (!(ocr >> 31));
	by_block = ocr >> 30 & 1;
	if (command(2, 0, R2, 0) || command(3, 0, R6, 0))
		goto bad;
	rca = REG32(SD + 0x10) & 0xffff0000;
	if (command(7, rca, R1B, 0) || command(16, 512, R1, 0) || app_command(6, 2, R1))
		goto bad;
	REG8(SD + 0x28) |= 2;				/* 4 wires */

	khz = 25000;
	if (!data(6, 0x80fffff1, 0, status, 64, 1) && (status[16] & 15) == 1) {
		REG8(SD + 0x28) |= 4;			/* high speed */
		khz = 50000;
	}
	khz = set_clock(khz);
	if (khz < 0)
		goto bad;
	ready = 1;
	kprintf("SD card: 4 wires, %d kHz\n", khz);
	return 0;
bad:
	kprintf("SD card: does not start (state %x, clock was %x)\n", REG32(SD + 0x24), old);
	return -1;
}
#endif

int storage_rw(int write, uint64_t lba, void *p, uint32_t count)
{
	uint8_t *b = p;

	while (ready && count) {
		uint32_t n = count > 1024 ? 1024 : count;
		uint32_t arg = by_block ? lba : lba * 512;
		int try;

		for (try = 0; try < 3; try++) {
			if (!data((write ? 24 : 17) + (n > 1), arg, write, b, 512, n))
				break;
			set_clock(25000);		/* perhaps it was too fast */
		}
		if (try == 3) {
			kprintf(NAME ": %s error at sector %lu\n", write ? "write" : "read", lba);
			return -1;
		}
		b += 512 * n, lba += n, count -= n;
	}
	return ready ? 0 : -1;
}

/* the card is ready when the last command with "busy" is */
void storage_stop(void)
{
	for (uint64_t t = csr_read(time); ready && REG32(SD + 0x24) & 3 && csr_read(time) - t < 1000 * TIMER_MS;)
		;
	ready = 0;
}
