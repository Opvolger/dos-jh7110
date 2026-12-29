// SPDX-License-Identifier: GPL-2.0-or-later
/* SNDTEST.EXE: 2 s of 1000 Hz left and 1500 Hz right (22050 Hz, 16 bits), then a beep */
#include "util.h"

static long bios(int nr, uint64_t ax, uint64_t bx, uint64_t cx, uint64_t dx)
{
	register uint64_t a0 asm("a0") = ax, a1 asm("a1") = bx, a2 asm("a2") = cx, a3 asm("a3") = dx;
	register uint64_t a7 asm("a7") = nr;

	asm volatile("ecall" : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3) : "r"(a7)
		     : "a4", "a5", "a6", "t0", "t1", "memory");
	return a0;
}

enum { RATE = 22050, N = RATE * 2 };
static int16_t data[N][2];

/* a sine: s[i+1] = 2 cos(step) s[i] - s[i-1] */
static void sine(int channel, double step)
{
	double q = step * step, two_cos = 2 - q + q * q / 12 - q * q * q / 360;
	double old = -step * (1 - q / 6 + q * q / 120), now = 0;

	for (int i = 0; i < N; i++) {
		double new = two_cos * now - old;

		data[i][channel] = now * 8000;
		old = now, now = new;
	}
}

int main(void)
{
	uint64_t t;
	int pos = 0;

	if (bios(0x66, 0, 0, 0, 0) != 0x100)
		return print("no sound\r\n"), 1;
	sine(0, 6.283185307179586 * 1000 / RATE);
	sine(1, 6.283185307179586 * 1500 / RATE);
	bios(0x66, 0x0100, RATE, 2 << 8 | 16, 0);
	t = bios(0x1a, 0xf000, 0, 0, 0);
	while (pos < N)
		pos += bios(0x66, 0x0200, 0, N - pos > 2000 ? 2000 : N - pos, P(data[pos]));
	while (bios(0x66, 0x0300, 0, 0, 0))
		;
	t = bios(0x1a, 0xf000, 0, 0, 0) - t;
	print("played 2000 ms in "), num(t / 1000, 0), print(" ms\r\n");
	print("beep\a\r\n");
	bios(0x15, 0x8600, 0, 7, 0);			/* 0.46 s: the beep would stop with us */
	return 0;
}
