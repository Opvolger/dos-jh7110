// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * NVMETEST.EXE: "w" writes a file of 64 MB, "r" checks it (also after a reboot). The data depends
 * on the place in the file. Odd sizes and odd addresses use all the ways through the disk driver.
 */
#include "util.h"

#define SIZE size_of_file
#define MAX 60000u

static uint32_t buf[MAX / 4 + 4];
static int failures;
static uint32_t size_of_file = 64u << 20;	/* a second argument gives another number of MB, 1 to 99 */

static uint8_t value(uint32_t pos) { return (pos * 0x9e3779b1u) >> 24 ^ pos >> 16; }

static uint32_t ticks(void)
{
	register uint64_t a0 asm("a0") = 0, a2 asm("a2"), a3 asm("a3"), a7 asm("a7") = 0x1a;

	asm volatile("ecall" : "+r"(a0), "=r"(a2), "=r"(a3) : "r"(a7) : "a1", "a4", "a5", "a6", "t0", "t1", "memory");
	return (a2 & 0xffff) << 16 | (a3 & 0xffff);
}

static void fail(const char *what, uint32_t pos)
{
	print("FAIL "), print(what), print(" at "), num(pos, 0), print("\r\n");
	failures++;
}

static uint32_t block(int i, uint32_t left)
{
	static const uint32_t sizes[] = { 60000, 512, 1, 32768, 4096, 777, 49152, 60000 };
	uint32_t n = sizes[i & 7];

	return n < left ? n : left;
}

static void speed(const char *what, uint32_t t)
{
	if (!t)
		t = 1;
	print(what), num((uint64_t)(SIZE >> 10) * 182 / 10 / t, 0), print(" KB/s\r\n");
}

static int check_part(int h, uint32_t pos, uint8_t *b, uint32_t n)
{
	long got = dread(h, b, n);

	if (got != (long)n)
		return fail("read", pos), -1;
	for (uint32_t k = 0; k < n; k++)
		if (b[k] != value(pos + k))
			return fail("data", pos + k), -1;
	return 0;
}

int main(int argc, char **argv)
{
	int write = argc > 1 && same(argv[1], "W"), i;

	if (argc > 2) {
		size_of_file = 0;
		for (const char *p = argv[2]; *p >= '0' && *p <= '9' && p < argv[2] + 2; p++)
			size_of_file = size_of_file * 10 + *p - '0';
		size_of_file = (size_of_file ? size_of_file : 1) << 20;
	}
	uint32_t pos, n, t, seed = 1;
	long h = write ? dcreat("BIG.DAT") : dopen("BIG.DAT", 0);

	if (h < 0)
		return error(h), 1;
	for (pos = 0, i = 0; write && pos < SIZE; pos += n, i++) {
		uint8_t *b = (uint8_t *)buf + (i / 8 & 3);

		n = block(i, SIZE - pos);
		for (uint32_t k = 0; k < n; k++)
			b[k] = value(pos + k);
		if (dwrite(h, b, n) != (long)n) {
			fail("write", pos);
			break;
		}
	}
	if (write) {
		if (dclose(h) < 0)
			fail("close", 0);
		h = dopen("BIG.DAT", 0);
		if (h < 0)
			return error(h), 1;
	}
	for (pos = 0, i = 3; pos < SIZE && !failures; pos += n, i++) {	/* other sizes than "w" */
		n = block(i, SIZE - pos);
		check_part(h, pos, (uint8_t *)buf + (i / 8 & 3), n);
	}
	for (i = 0; i < 500 && !failures; i++) {			/* at random places */
		seed = seed * 1103515245 + 12345;
		pos = (seed >> 1) % (SIZE - MAX);
		if (dos(0x4200, h, pos >> 16, pos & 0xffff) < 0)
			fail("seek", pos);
		check_part(h, pos, (uint8_t *)buf, 1 + (seed >> 5) % 5000);
	}
	dos(0x4200, h, 0, 0);
	t = ticks();
	for (pos = 0; pos < SIZE; pos += n) {
		n = SIZE - pos < 32768 ? SIZE - pos : 32768;
		if (dread(h, buf, n) != (long)n) {
			fail("read", pos);
			break;
		}
	}
	speed("read: ", ticks() - t);
	dclose(h);
	if (write) {
		h = dcreat("SPEED.DAT");
		t = ticks();
		for (pos = 0; pos < SIZE; pos += 32768)
			if (dwrite(h, buf, 32768) != 32768) {
				fail("write", pos);
				break;
			}
		dclose(h);
		speed("write: ", ticks() - t);
		dos(0x4100, 0, 0, P("SPEED.DAT"));
	}
	num(failures, 0), print(" failures\r\n");
	return failures != 0;
}
