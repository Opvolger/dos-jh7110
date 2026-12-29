// SPDX-License-Identifier: GPL-2.0-or-later
/* What the compiler itself needs, and the end of a program */
#include <dos.h>
#include <stddef.h>

_Noreturn void _dos_exit(int code)
{
	register long a0 asm("a0") = 0x4c00 | (code & 255);
	register long a7 asm("a7") = 0x21;

	asm volatile("ecall" :: "r"(a0), "r"(a7));
	__builtin_unreachable();
}

void *memcpy(void *d, const void *s, size_t n)
{
	for (char *p = d; n--; )
		*p++ = *(const char *)s, s = (const char *)s + 1;
	return d;
}

void *memmove(void *d, const void *s, size_t n)
{
	char *p = d;
	const char *q = s;

	if (p < q)
		while (n--)
			*p++ = *q++;
	else
		while (n--)
			p[n] = q[n];
	return d;
}

void *memset(void *d, int c, size_t n)
{
	for (char *p = d; n--; )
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
