// SPDX-License-Identifier: GPL-2.0-or-later
/* VIDTEST.EXE: "t" shows all characters and colours, "g" a 320x200 picture and its speed */
#include "util.h"

static uint64_t bios(int nr, uint64_t ax, uint64_t bx, uint64_t cx, uint64_t dx)
{
	register uint64_t a0 asm("a0") = ax, a1 asm("a1") = bx, a2 asm("a2") = cx, a3 asm("a3") = dx;
	register uint64_t a7 asm("a7") = nr;

	asm volatile("ecall" : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3) : "r"(a7)
		     : "a4", "a5", "a6", "t0", "t1", "memory");
	return a0;
}
#define micros() bios(0x1a, 0xf000, 0, 0, 0)

static void text(void)
{
	bios(0x10, 0x0003, 0, 0, 0);
	for (int c = 0; c < 256; c++) {			/* 32 characters per line */
		bios(0x10, 0x0200, 0, 0, (c / 32) << 8 | (c % 32 * 2));
		bios(0x10, 0x0900 | c, 7, 1, 0);
	}
	for (int a = 0; a < 14 * 16; a++) {		/* 16 colours on 14 backgrounds */
		bios(0x10, 0x0200, 0, 0, (9 + a / 16) << 8 | a % 16 * 3);
		bios(0x10, 0x0900 | 'A', a, 2, 0);
	}
	bios(0x10, 0x0200, 0, 0, 24 << 8);
	print("\033[1;33;44mANSI yellow on blue\033[0m normal");
}

static void graphics(void)
{
	uint8_t *p, pal[3] = { 63, 32, 0 };
	uint64_t t;

	bios(0x10, 0x0013, 0, 0, 0);
	p = (uint8_t *)bios(0x10, 0xf000, 0, 0, 0);
	t = micros();
	for (int i = 0; i < 100; i++) {
		for (int y = 0; y < 200; y++)
			for (int x = 0; x < 320; x++)
				p[y * 320 + x] = x + y + i;
		bios(0x10, 0xf100, 0, 0, 0);
	}
	t = micros() - t;
	print("100 pictures: "), num(t / 100, 0), print(" us each\r\n");
	t = micros();
	for (int i = 0; i < 60; i++)
		bios(0x10, 0xf101, 0, 0, 0);
	t = micros() - t;
	print("with the vertical blank: "), num(t / 60, 0), print(" us each\r\n");
	bios(0x10, 0x1012, 200, 1, P(pal));		/* the last picture: the palette in blocks */
	for (int y = 0; y < 200; y++)
		for (int x = 0; x < 320; x++)
			p[y * 320 + x] = y >= 192 ? 200 : x == 0 || x == 319 || y == 0 ? 15 : y / 12 * 16 + x / 20;
	bios(0x10, 0xf101, 0, 0, 0);
}

int main(int argc, char **argv)
{
	int g = argc > 1 && same(argv[1], "G");

	if (g)
		graphics();
	else
		text();
	bios(0x16, 0, 0, 0, 0);				/* until a key */
	bios(0x10, 0x0003, 0, 0, 0);
	return 0;
}
