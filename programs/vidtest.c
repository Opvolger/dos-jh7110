// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * VIDTEST.EXE: "t" shows all characters and colours, "g" a 320x200 picture and its speed,
 * "v" a list of the VESA modes, "v 105" a test picture in mode 105h
 */
#include "util.h"

static uint64_t bios(int nr, uint64_t ax, uint64_t bx, uint64_t cx, uint64_t dx)
{
	register uint64_t a0 asm("a0") = ax, a1 asm("a1") = bx, a2 asm("a2") = cx, a3 asm("a3") = dx;
	register uint64_t a7 asm("a7") = nr;

	asm volatile("ecall" : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3) : "r"(a7)
		     : "a4", "a5", "a6", "t0", "t1", "memory");
	return a0;
}
/* VBE: INT 10h AX=4Fxxh; returns 1 if it worked. The pointer goes in DI, the results come in vesa_b */
static uint64_t vesa_b;
static int vesa(unsigned al, uint64_t bx, uint64_t cx, uint64_t dx, void *di)
{
	register uint64_t a0 asm("a0") = 0x4f00 | al, a1 asm("a1") = bx, a2 asm("a2") = cx, a3 asm("a3") = dx;
	register uint64_t a5 asm("a5") = P(di), a7 asm("a7") = 0x10;

	asm volatile("ecall" : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3), "+r"(a5) : "r"(a7)
		     : "a4", "a6", "t0", "t1", "memory");
	vesa_b = a1;
	return (a0 & 0xffff) == 0x4f;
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

static uint8_t block[512] __attribute__((aligned(8)));
#define WORD(at) (*(uint16_t *)(block + (at)))

static void hex(unsigned v)
{
	char b[4] = { "0123456789ABCDEF"[v >> 8 & 15], "0123456789ABCDEF"[v >> 4 & 15], "0123456789ABCDEF"[v & 15], 0 };

	print(b), print("h");
}

static int vesa_list(void)
{
	uint16_t *list;

	if (!vesa(0x00, 0, 0, 0, block) || *(uint32_t *)block != 0x41534556)
		return print("no VESA\r\n"), 1;
	print((char *)(uint64_t)*(uint32_t *)(block + 6));
	print(", VBE "), num(block[5], 0), print("."), num(block[4], 0), print("\r\n");
	for (list = (uint16_t *)(uint64_t)*(uint32_t *)(block + 14); *list != 0xffff; list++) {
		if (!vesa(0x01, 0, *list, 0, block))
			return print("error\r\n"), 1;
		hex(*list), num(WORD(18), 6), print(" x"), num(WORD(20), 5), num(block[25], 4), print(" bits\r\n");
	}
	return 0;
}

/* 8 x 8 blocks, more red to the right and more green down, blue 128, in a white border; same for all modes */
static int vesa_picture(const char *arg)
{
	unsigned nr = 0, w, h, pitch, deep;
	static uint8_t pal[65][4];
	uint8_t *p;
	uint64_t t;

	for (; *arg; arg++)
		nr = nr * 16 + (*arg <= '9' ? *arg - '0' : (*arg & 0xdf) - 'A' + 10);
	if (!vesa(0x01, 0, nr, 0, block) || !vesa(0x02, 0x4000 | nr, 0, 0, 0))
		return print("this mode is not there\r\n"), 1;
	w = WORD(18), h = WORD(20), pitch = WORD(16), deep = block[25] == 32;
	p = *(uint8_t **)(block + 72);		/* ours: 64 bits; the standard has only 32, at 40 */
	for (int i = 0; i < 65; i++) {
		pal[i][2] = i == 64 ? 255 : i % 8 * 36;
		pal[i][1] = i == 64 ? 255 : i / 8 * 36;
		pal[i][0] = i == 64 ? 255 : 128;
	}
	if (!deep && (!vesa(0x08, 0x0800, 0, 0, 0) || !vesa(0x09, 0, 65, 0, pal)))
		return print("palette: error\r\n"), 1;
	t = micros();
	for (unsigned y = 0; y < h; y++)
		for (unsigned x = 0; x < w; x++) {
			int c = x < w / 64 || x >= w - w / 64 || y < h / 48 || y >= h - h / 48 ? 64
				: (int)(y * 8 / h * 8 + x * 8 / w);

			if (deep)
				((uint32_t *)(p + y * pitch))[x] = *(uint32_t *)pal[c];
			else
				p[y * pitch + x] = c;
		}
	t = micros() - t;
	vesa(0x03, 0, 0, 0, 0);
	print("mode "), hex(vesa_b), print(": "), num(w, 0), print("x"), num(h, 0), print(", drawn in "), num(t, 0);
	if (!deep) {				/* the clock interrupt must show it, without a call */
		print(" us, waiting\r\n");
		bios(0x15, 0x8600, 3, 0, 0);
		t = micros();
		for (int i = 0; i < 20; i++)
			bios(0x10, 0xf100, 0, 0, 0);
		t = micros() - t;
		num(t / 20, 0);
	}
	print(" us each\r\n");
	t = micros();
	for (int i = 0; i < 61; i++) {
		vesa(0x07, 0x80, 0, 0, 0);
		if (!i)
			t = micros();
	}
	t = micros() - t;
	print("with the vertical blank: "), num(t / 60, 0), print(" us each\r\n");
	return 0;
}

int main(int argc, char **argv)
{
	if (argc > 1 && same(argv[1], "V")) {
		if (argc < 3)
			return vesa_list();
		if (vesa_picture(argv[2])) {
			bios(0x10, 0x0003, 0, 0, 0);
			return 1;
		}
		bios(0x16, 0, 0, 0, 0);
		bios(0x10, 0x0003, 0, 0, 0);
		return 0;
	}
	int g = argc > 1 && same(argv[1], "G");

	if (g)
		graphics();
	else
		text();
	bios(0x16, 0, 0, 0, 0);				/* until a key */
	bios(0x10, 0x0003, 0, 0, 0);
	return 0;
}
