/* SPDX-License-Identifier: GPL-2.0-or-later */
/* INT 21h calls and simple output, for the test programs and the temporary shell */
#pragma once
#include <stddef.h>
#include <stdint.h>

struct regs { uint64_t ax, bx, cx, dx, si, di, flags, ds, es; };

static inline void intdos(struct regs *r)
{
	register uint64_t a0 asm("a0") = r->ax;
	register uint64_t a1 asm("a1") = r->bx;
	register uint64_t a2 asm("a2") = r->cx;
	register uint64_t a3 asm("a3") = r->dx;
	register uint64_t a4 asm("a4") = r->si;
	register uint64_t a5 asm("a5") = r->di;
	register uint64_t a6 asm("a6");
	register uint64_t a7 asm("a7") = 0x21;
	register uint64_t t0 asm("t0") = r->ds;
	register uint64_t t1 asm("t1") = r->es;

	asm volatile("ecall" : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3), "+r"(a4), "+r"(a5),
		     "=r"(a6), "+r"(t0), "+r"(t1) : "r"(a7) : "memory");
	*r = (struct regs){ a0, a1, a2, a3, a4, a5, a6, t0, t1 };
}

/* returns AX, or -(error code) if the carry flag is set */
static inline long dos(unsigned ax, uint64_t bx, uint64_t cx, uint64_t dx)
{
	struct regs r = { .ax = ax, .bx = bx, .cx = cx, .dx = dx };

	intdos(&r);
	return r.flags & 1 ? -(long)(r.ax & 0xffff) : (long)r.ax;
}
#define P(p) ((uint64_t)(p))

static inline size_t len(const char *s)
{
	size_t n = 0;

	while (s[n])
		n++;
	return n;
}

static inline void print(const char *s) { dos(0x4000, 1, len(s), P(s)); }

static inline void num(uint64_t v, int width)
{
	char b[24], *p = b + sizeof(b);

	*--p = 0;
	do
		*--p = '0' + v % 10, v /= 10, width--;
	while (v);
	while (width-- > 0)
		*--p = ' ';
	print(p);
}

static inline void num2(unsigned v)
{
	char b[3] = { '0' + v / 10 % 10, '0' + v % 10, 0 };

	print(b);
}

static inline long dopen(const char *n, int mode) { return dos(0x3d00 | mode, 0, 0, P(n)); }
static inline long dcreat(const char *n) { return dos(0x3c00, 0, 0, P(n)); }
static inline long dread(int h, void *b, size_t n) { return dos(0x3f00, h, n, P(b)); }
static inline long dwrite(int h, const void *b, size_t n) { return dos(0x4000, h, n, P(b)); }
static inline long dclose(int h) { return dos(0x3e00, h, 0, 0); }

struct dta {				/* packed on x86 too: fields by hand */
	uint8_t b[43];
};
#define DTA_ATTR(d) ((d)->b[21])
#define DTA_TIME(d) ((d)->b[22] | (d)->b[23] << 8)
#define DTA_DATE(d) ((d)->b[24] | (d)->b[25] << 8)
#define DTA_SIZE(d) ((d)->b[26] | (d)->b[27] << 8 | (d)->b[28] << 16 | (uint32_t)(d)->b[29] << 24)
#define DTA_NAME(d) ((char *)(d)->b + 30)

static inline int same(const char *a, const char *upper)
{
	for (; *a && *upper; a++, upper++)
		if ((*a >= 'a' && *a <= 'z' ? *a - 32 : *a) != *upper)
			return 0;
	return *a == *upper;
}

static inline void error(long err)
{
	static const struct { int nr; const char *text; } msg[] = {
		{ 2, "File not found" }, { 3, "Path not found" }, { 5, "Access denied" },
		{ 15, "Invalid drive" }, { 18, "File not found" }, { 80, "File exists" },
	};

	for (size_t i = 0; i < sizeof(msg) / sizeof(*msg); i++)
		if (msg[i].nr == -err) {
			print(msg[i].text), print("\r\n");
			return;
		}
	print("Error "), num(-err, 0), print("\r\n");
}

/* INT 21h/4B00h; returns the exit code (high byte: how it ended) or -(error code) */
static inline long run_program(const char *name, const char *args)
{
	struct { uint32_t env, reserved; const void *tail, *fcb1, *fcb2, *sp, *pc; } eb = { 0 };
	char tail[128];
	size_t n = len(args);
	long rc;

	if (n > 126)
		n = 126;
	tail[0] = n;
	for (size_t i = 0; i < n; i++)
		tail[1 + i] = args[i];
	tail[1 + n] = '\r';
	eb.tail = tail;
	rc = dos(0x4b00, P(&eb), 0, P(name));
	return rc < 0 ? rc : dos(0x4d00, 0, 0, 0) & 0xffff;
}
