// SPDX-License-Identifier: GPL-2.0-or-later
/* What the compiler itself needs, and the end of a program */
#include <dos.h>
#include <stddef.h>
#include <stdint.h>

_Noreturn void _dos_exit(int code)
{
	register long a0 asm("a0") = 0x4c00 | (code & 255);
	register long a7 asm("a7") = 0x21;

	asm volatile("ecall" :: "r"(a0), "r"(a7));
	__builtin_unreachable();
}

/* 8 bytes at a time when both addresses can be aligned: the CPU cannot read across a boundary */
typedef uint64_t __attribute__((may_alias)) word;
#define MISALIGNED(p) ((uintptr_t)(p) & 7)

static void copy_up(char *d, const char *s, size_t n)
{
	if (n >= 16 && !MISALIGNED((uintptr_t)d ^ (uintptr_t)s)) {
		for (; MISALIGNED(d); n--)
			*d++ = *s++;
		for (; n >= 32; n -= 32, d += 32, s += 32) {
			uint64_t a = ((const word *)s)[0], b = ((const word *)s)[1];
			uint64_t c = ((const word *)s)[2], e = ((const word *)s)[3];
			((word *)d)[0] = a, ((word *)d)[1] = b;
			((word *)d)[2] = c, ((word *)d)[3] = e;
		}
		for (; n >= 8; n -= 8, d += 8, s += 8)
			*(word *)d = *(const word *)s;
	}
	while (n--)
		*d++ = *s++;
}

void *memcpy(void *d, const void *s, size_t n)
{
	copy_up(d, s, n);
	return d;
}

void *memmove(void *d, const void *s, size_t n)
{
	char *p = d;
	const char *q = s;

	if (p <= q || p >= q + n) {
		copy_up(d, s, n);
		return d;
	}
	if (n >= 16 && !MISALIGNED((uintptr_t)p ^ (uintptr_t)q)) {
		for (; MISALIGNED(p + n); n--)
			p[n - 1] = q[n - 1];
		for (; n >= 8; n -= 8)
			*(word *)(p + n - 8) = *(const word *)(q + n - 8);
	}
	while (n--)
		p[n] = q[n];
	return d;
}

void *memset(void *d, int c, size_t n)
{
	uint64_t all = (c & 0xff) * 0x0101010101010101ul;
	char *p = d;

	if (n >= 16) {
		for (; MISALIGNED(p); n--)
			*p++ = c;
		for (; n >= 8; n -= 8, p += 8)
			*(word *)p = all;
	}
	while (n--)
		*p++ = c;
	return d;
}

int memcmp(const void *a, const void *b, size_t n)
{
	for (const unsigned char *p = a, *q = b; n--; p++, q++)
		if (*p != *q)
			return *p - *q;
	return 0;
}
