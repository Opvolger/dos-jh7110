// SPDX-License-Identifier: GPL-2.0-or-later
#include <ctype.h>
#include <dos.h>
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int errno;

/* ---- end of the program ---- */

static void (*at_exit[32])(void);
static int at_exits;
__attribute__((weak)) void _stdio_exit(void) { }

int atexit(void (*f)(void))
{
	if (at_exits == 32)
		return -1;
	at_exit[at_exits++] = f;
	return 0;
}

void _exit(int code) { _dos_exit(code); }

void exit(int code)
{
	while (at_exits)
		at_exit[--at_exits]();
	_stdio_exit();
	_dos_exit(code);
}

void abort(void) { _dos_exit(3); }

void _assert_failed(const char *what, const char *file, int line)
{
	fprintf(stderr, "%s:%d: assertion failed: %s\n", file, line, what);
	exit(3);
}

char *getenv(const char *name)
{
	size_t n = strlen(name);

	for (char **e = environ; e && *e; e++)
		if (!strncasecmp(*e, name, n) && (*e)[n] == '=')
			return *e + n + 1;
	return NULL;
}

/* ---- memory: a list of free blocks, sorted by address; DOS gives 64 KB or more at a time ---- */

struct block { size_t size; struct block *next; };	/* size includes this header */
#define HEADER sizeof(struct block)
static struct block *free_list;

void free(void *p)
{
	struct block *b, **q;

	if (!p)
		return;
	b = (struct block *)p - 1;
	for (q = &free_list; *q && *q < b; q = &(*q)->next)
		if ((char *)*q + (*q)->size == (char *)b) {	/* join with the one before */
			(*q)->size += b->size;
			b = *q;
			goto join_next;
		}
	b->next = *q;
	*q = b;
join_next:
	if (b->next && (char *)b + b->size == (char *)b->next) {
		b->size += b->next->size;
		b->next = b->next->next;
	}
}

int putenv(char *s)
{
	(void)s;
	errno = ENOMEM;
	return -1;
}

void *malloc(size_t n)
{
	if (n > PTRDIFF_MAX - 0x20000) {
		errno = ENOMEM;
		return NULL;
	}
	n = (n + HEADER + 15) & ~15ul;
	for (;;) {
		for (struct block **q = &free_list; *q; q = &(*q)->next) {
			struct block *b = *q;
			if (b->size < n)
				continue;
			if (b->size >= n + 2 * HEADER) {
				struct block *rest = (struct block *)((char *)b + n);
				rest->size = b->size - n;
				rest->next = b->next;
				*q = rest;
				b->size = n;
			} else {
				*q = b->next;
			}
			return b + 1;
		}
		size_t want = n < 0x10000 ? 0x10000 : n;
		long seg = want >> 4 > UINT32_MAX ? -1 : dos_call(0x4800, want >> 4, 0, 0);
		if (seg < 0) {
			errno = ENOMEM;
			return NULL;
		}
		struct block *b = MK_FP(seg, 0);
		b->size = want;
		free(b + 1);
	}
}

void *calloc(size_t n, size_t size)
{
	size_t total;
	void *p = __builtin_mul_overflow(n, size, &total) ? NULL : malloc(total);

	return p ? memset(p, 0, total) : NULL;
}

void *realloc(void *p, size_t n)
{
	size_t old;
	void *q;

	if (!p)
		return malloc(n);
	old = ((struct block *)p - 1)->size - HEADER;
	if (n <= old) {				/* give a large rest back */
		struct block *b = (struct block *)p - 1;

		n = (n + HEADER + 15) & ~15ul;
		if (b->size >= n + 4096) {
			struct block *rest = (struct block *)((char *)b + n);

			rest->size = b->size - n;
			b->size = n;
			free(rest + 1);
		}
		return p;
	}
	q = malloc(n);
	if (q) {
		memcpy(q, p, old);
		free(p);
	}
	return q;
}

/* ---- numbers ---- */

static int digit(int c)
{
	return isdigit(c) ? c - '0' : isalpha(c) ? tolower(c) - 'a' + 10 : 99;
}

static unsigned long number(const char *s, char **end, int base, int *neg, int *over)
{
	const char *start = s;
	unsigned long v = 0;
	int any = 0;

	*neg = *over = 0;
	while (isspace((unsigned char)*s))
		s++;
	if (*s == '-' || *s == '+')
		*neg = *s++ == '-';
	if ((base == 0 || base == 16) && s[0] == '0' && (s[1] | 32) == 'x' &&
	    digit((unsigned char)s[2]) < 16)
		s += 2, base = 16;
	else if (base == 0)
		base = *s == '0' ? 8 : 10;
	for (; digit((unsigned char)*s) < base; s++, any = 1)
		if (__builtin_mul_overflow(v, (unsigned long)base, &v) ||
		    __builtin_add_overflow(v, (unsigned long)digit((unsigned char)*s), &v))
			*over = 1;
	if (end)
		*end = (char *)(any ? s : start);
	return v;
}

unsigned long strtoul(const char *s, char **end, int base)
{
	int neg, over;
	unsigned long v = number(s, end, base, &neg, &over);

	if (over) {
		errno = ERANGE;
		return ULONG_MAX;
	}
	return neg ? -v : v;
}

long strtol(const char *s, char **end, int base)
{
	int neg, over;
	unsigned long v = number(s, end, base, &neg, &over);

	if (over || v > (unsigned long)LONG_MAX + neg) {
		errno = ERANGE;
		return neg ? LONG_MIN : LONG_MAX;
	}
	return neg ? (long)-v : (long)v;
}

int atoi(const char *s) { return strtol(s, NULL, 10); }
long atol(const char *s) { return strtol(s, NULL, 10); }
int abs(int v) { return v < 0 ? -v : v; }
long labs(long v) { return v < 0 ? -v : v; }

static double ten_to(int e)
{
	double r = 1, b = 10;

	for (; e; e >>= 1, b *= b)
		if (e & 1)
			r *= b;
	return r;
}

/* the last digit can be off by one for numbers with a large exponent */
double strtod(const char *s, char **end)
{
	const char *start = s;
	unsigned long v = 0;
	int neg = 0, any = 0, e = 0;
	double d;

	while (isspace((unsigned char)*s))
		s++;
	if (*s == '-' || *s == '+')
		neg = *s++ == '-';
	for (int point = 0; ; s++) {
		if (*s == '.' && !point) {
			point = 1;
			continue;
		}
		if (!isdigit((unsigned char)*s))
			break;
		any = 1;
		if (v < 1000000000000000000ul)
			v = v * 10 + *s - '0', e -= point;
		else
			e += !point;
	}
	if (!any) {
		if (end)
			*end = (char *)start;
		return 0;
	}
	if ((*s | 32) == 'e') {
		const char *p = s + 1;
		int minus = 0, x = 0;
		if (*p == '-' || *p == '+')
			minus = *p++ == '-';
		if (isdigit((unsigned char)*p)) {
			for (; isdigit((unsigned char)*p); p++)
				if (x < 10000)
					x = x * 10 + *p - '0';
			s = p;
			e += minus ? -x : x;
		}
	}
	if (end)
		*end = (char *)s;
	d = v;
	if (v && e > 0) {
		d = e > 308 ? __builtin_inf() : d * ten_to(e);
	} else if (v && e < 0) {
		if (e < -308)		/* in two steps: 10^309 does not exist */
			d /= 1e308, e = e < -616 ? -308 : e + 308;
		d /= ten_to(-e);
	}
	if (v && (d == 0 || d > 1.7976931348623157e308))
		errno = ERANGE;
	return neg ? -d : d;
}

double atof(const char *s) { return strtod(s, NULL); }

char *ultoa(unsigned long v, char *s, int base)
{
	char b[65], *p = b + 64, *d = s;

	*p = 0;
	do
		*--p = "0123456789abcdefghijklmnopqrstuvwxyz"[v % base];
	while (v /= base);
	while ((*d++ = *p++))
		;
	return s;
}

char *ltoa(long v, char *s, int base)
{
	if (v < 0 && base == 10) {
		*s = '-';
		ultoa(-(unsigned long)v, s + 1, base);
		return s;
	}
	return ultoa(v, s, base);
}

char *itoa(int v, char *s, int base) { return ltoa(base == 10 ? v : (long)(unsigned)v, s, base); }

static unsigned long seed = 1;
void srand(unsigned s) { seed = s; }
int rand(void) { return (seed = seed * 6364136223846793005ul + 1442695040888963407ul) >> 33; }

/* ---- sorting and searching ---- */

static void swap(char *a, char *b, size_t n)
{
	while (n--) {
		char t = *a;
		*a++ = *b;
		*b++ = t;
	}
}

void qsort(void *base, size_t n, size_t size, int (*cmp)(const void *, const void *))
{
	char *a = base;

	/* heap sort: never slow, no recursion */
	for (size_t start = n / 2, end = n; end > 1; ) {
		size_t root, child;
		if (start)
			start--;
		else if (--end)
			swap(a, a + end * size, size);
		for (root = start; (child = 2 * root + 1) < end; root = child) {
			if (child + 1 < end && cmp(a + child * size, a + (child + 1) * size) < 0)
				child++;
			if (cmp(a + root * size, a + child * size) >= 0)
				break;
			swap(a + root * size, a + child * size, size);
		}
	}
}

void *bsearch(const void *key, const void *base, size_t n, size_t size,
	      int (*cmp)(const void *, const void *))
{
	size_t lo = 0;

	while (lo < n) {
		size_t mid = lo + (n - lo) / 2;
		const char *p = (const char *)base + mid * size;
		int c = cmp(key, p);
		if (!c)
			return (void *)p;
		if (c > 0)
			lo = mid + 1;
		else
			n = mid;
	}
	return NULL;
}
