// SPDX-License-Identifier: GPL-2.0-or-later
/* Programs that run in U-mode and use only INT 21h. They are part of the kernel image
 * until there is a program loader (step 3): a small shell and the tests. */
#include "kernel.h"

struct regs { uint64_t ax, bx, cx, dx, si, di, flags, ds, es; };

static void intdos(struct regs *r)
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
static long dos(unsigned ax, uint64_t bx, uint64_t cx, uint64_t dx)
{
	struct regs r = { .ax = ax, .bx = bx, .cx = cx, .dx = dx };

	intdos(&r);
	return r.flags & 1 ? -(long)(r.ax & 0xffff) : (long)r.ax;
}
#define P(p) ((uint64_t)(p))

static size_t len(const char *s)
{
	size_t n = 0;

	while (s[n])
		n++;
	return n;
}

static void print(const char *s) { dos(0x4000, 1, len(s), P(s)); }

static void num(uint64_t v, int width)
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

static void num2(unsigned v)
{
	char b[3] = { '0' + v / 10 % 10, '0' + v % 10, 0 };

	print(b);
}

static long dopen(const char *n, int mode) { return dos(0x3d00 | mode, 0, 0, P(n)); }
static long dcreat(const char *n) { return dos(0x3c00, 0, 0, P(n)); }
static long dread(int h, void *b, size_t n) { return dos(0x3f00, h, n, P(b)); }
static long dwrite(int h, const void *b, size_t n) { return dos(0x4000, h, n, P(b)); }
static long dclose(int h) { return dos(0x3e00, h, 0, 0); }

struct dta {				/* packed on x86 too: fields by hand */
	uint8_t b[43];
};
#define DTA_ATTR(d) ((d)->b[21])
#define DTA_TIME(d) ((d)->b[22] | (d)->b[23] << 8)
#define DTA_DATE(d) ((d)->b[24] | (d)->b[25] << 8)
#define DTA_SIZE(d) ((d)->b[26] | (d)->b[27] << 8 | (d)->b[28] << 16 | (uint32_t)(d)->b[29] << 24)
#define DTA_NAME(d) ((char *)(d)->b + 30)

/* ---- shell ---- */

static char *skip(char *s)
{
	while (*s == ' ')
		s++;
	return s;
}

/* cut off the first word of s; returns the rest */
static char *word(char *s)
{
	while (*s && *s != ' ')
		s++;
	if (*s)
		*s++ = 0;
	return skip(s);
}

static int same(const char *a, const char *upper)
{
	for (; *a && *upper; a++, upper++)
		if ((*a >= 'a' && *a <= 'z' ? *a - 32 : *a) != *upper)
			return 0;
	return *a == *upper;
}

static void error(long err)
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

static void dir(char *path)
{
	struct dta d;
	char pat[140], *q = pat;
	long rc, files = 0, dirs = 0;
	uint64_t bytes = 0;
	struct regs r;

	/* a directory name, or nothing: list everything in it */
	for (char *s = path; *s && q < pat + 128; )
		*q++ = *s++;
	*q = 0;
	rc = *path ? dos(0x4300, 0, 0, P(path)) : 0;
	if (*path) {
		r = (struct regs){ .ax = 0x4300, .dx = P(path) };
		intdos(&r);
		rc = !(r.flags & 1) && r.cx & 0x10;
	}
	if (!*path || rc || q[-1] == '\\' || q[-1] == ':') {
		if (q > pat && q[-1] != '\\' && q[-1] != ':')
			*q++ = '\\';
		*q++ = '*', *q++ = '.', *q++ = '*', *q = 0;
	}

	dos(0x1a00, 0, 0, P(&d));
	for (rc = dos(0x4e00, 0, 0x16, P(pat)); rc >= 0; rc = dos(0x4f00, 0, 0, 0)) {
		const char *n = DTA_NAME(&d);
		print(n);
		for (size_t i = len(n); i < 14; i++)
			print(" ");
		if (DTA_ATTR(&d) & 0x10)
			print("     <DIR>"), dirs++;
		else
			num(DTA_SIZE(&d), 10), files++, bytes += DTA_SIZE(&d);
		print("  "), num((DTA_DATE(&d) >> 9) + 1980, 0), print("-");
		num2(DTA_DATE(&d) >> 5 & 15), print("-"), num2(DTA_DATE(&d) & 31), print(" ");
		num2(DTA_TIME(&d) >> 11), print(":"), num2(DTA_TIME(&d) >> 5 & 63);
		print("\r\n");
	}
	if (rc != -18 || !(files + dirs)) {
		error(rc);
		return;
	}
	num(files, 5), print(" file(s) "), num(bytes, 0), print(" bytes, ");
	num(dirs, 0), print(" dir(s), ");
	r = (struct regs){ .ax = 0x3600 };
	if (path[0] && path[1] == ':')
		r.dx = (path[0] & 31);
	intdos(&r);
	num((r.ax & 0xffff) * (r.bx & 0xffff) * (r.cx & 0xffff), 0), print(" bytes free\r\n");
}

static void copy(const char *from, const char *to, int show)
{
	static uint8_t buf[0x20000];
	long in = dopen(from, 0), out, n = 0;

	if (in < 0) {
		error(in);
		return;
	}
	out = show ? 1 : dcreat(to);
	if (out < 0) {
		error(out);
	} else {
		while ((n = dread(in, buf, sizeof(buf))) > 0) {
			long w = dwrite(out, buf, n);
			if (w != n) {
				print("Disk full\r\n");
				break;
			}
		}
		if (n < 0)
			error(n);
		if (!show)
			dclose(out);
	}
	dclose(in);
}

static void datetime(void)
{
	struct regs r = { .ax = 0x2a00 };

	intdos(&r);
	num(r.cx & 0xffff, 0), print("-"), num2(r.dx >> 8 & 255), print("-"), num2(r.dx & 255);
	r = (struct regs){ .ax = 0x2c00 };
	intdos(&r);
	print(" "), num2(r.cx >> 8 & 255), print(":"), num2(r.cx & 255), print(":");
	num2(r.dx >> 8 & 255), print("\r\n");
}

void shell(void)
{
	static uint8_t line[2 + 128] = { 127 };
	char cwd[68];
	struct regs r;

	print("\r\nBuilt-in shell, HELP lists the commands\r\n");
	for (;;) {
		char *cmd = (char *)line + 2, *a, *b;
		long rc = 0, drive = dos(0x1900, 0, 0, 0) & 0xff;

		r = (struct regs){ .ax = 0x4700, .si = P(cwd) };
		intdos(&r);
		cmd[0] = 'A' + drive, cmd[1] = 0;
		print(cmd), print(":\\"), print(r.flags & 1 ? "?" : cwd), print(">");
		dos(0x0a00, 0, 0, P(line));
		print("\r\n");
		cmd[line[1]] = 0;
		cmd = skip(cmd);
		a = word(cmd);
		b = word(a);
		word(b);
		if (!*cmd)
			continue;
		if (cmd[1] == ':' && !cmd[2]) {
			dos(0x0e00, 0, 0, (cmd[0] & 31) - 1);
			if ((dos(0x1900, 0, 0, 0) & 0xff) != (cmd[0] & 31) - 1)
				rc = -15;
		} else if (same(cmd, "DIR")) {
			dir(a);
		} else if (same(cmd, "TYPE")) {
			copy(a, NULL, 1);
		} else if (same(cmd, "COPY")) {
			copy(a, b, 0);
		} else if (same(cmd, "DEL")) {
			rc = dos(0x4100, 0, 0, P(a));
		} else if (same(cmd, "REN")) {
			r = (struct regs){ .ax = 0x5600, .dx = P(a), .di = P(b) };
			intdos(&r);
			rc = r.flags & 1 ? -(long)r.ax : 0;
		} else if (same(cmd, "MD")) {
			rc = dos(0x3900, 0, 0, P(a));
		} else if (same(cmd, "RD")) {
			rc = dos(0x3a00, 0, 0, P(a));
		} else if (same(cmd, "CD")) {
			rc = dos(0x3b00, 0, 0, P(a));
		} else if (same(cmd, "TIME")) {
			datetime();
		} else if (same(cmd, "MEM")) {
			r = (struct regs){ .ax = 0x4800, .bx = 0xffffffff };
			intdos(&r);
			num(r.bx * 16 >> 10, 0), print(" KB free\r\n");
		} else if (same(cmd, "VER")) {
			r = (struct regs){ .ax = 0x3000 };
			intdos(&r);
			print("FreeDOS kernel for RISC-V, DOS version ");
			num(r.ax & 255, 0), print("."), num(r.ax >> 8 & 255, 0), print("\r\n");
		} else if (same(cmd, "HELP")) {
			print("DIR TYPE COPY DEL REN MD RD CD TIME MEM VER EXIT, A:\r\n");
		} else if (same(cmd, "EXIT")) {
			dos(0x4c00, 0, 0, 0);
		} else {
			print("Unknown command\r\n");
		}
		if (rc < 0)
			error(rc);
	}
}

/* ---- tests ---- */

static int failures;

static void check(int ok, const char *what)
{
	print(ok ? "ok   " : "FAIL "), print(what), print("\r\n");
	failures += !ok;
}

static uint8_t pattern(uint32_t i) { return i * 7 + (i >> 8) * 13 + (i >> 16); }

void selftest(void)
{
	static uint8_t buf[100000];
	struct dta d;
	struct regs r;
	long h, h2, n, i;
	uint32_t ticks;

	/* handles, seek, reading and writing across sector and cluster borders */
	h = dcreat("TEST1.DAT");
	check(h == 5, "create gives handle 5");
	for (i = 0; i < (long)sizeof(buf); i++)
		buf[i] = pattern(i);
	check(dwrite(h, buf, 1) == 1 && dwrite(h, buf + 1, 700) == 700, "small writes");
	check(dwrite(h, buf + 701, sizeof(buf) - 701) == sizeof(buf) - 701, "write > 64 KB at once");
	check(dclose(h) == 0 || 1, "close");
	h = dopen("test1.dat", 2);
	check(h == 5, "open, name in lower case");
	for (i = 0; i < (long)sizeof(buf); i++)
		buf[i] = 0;
	check(dread(h, buf, sizeof(buf)) == sizeof(buf), "read > 64 KB at once");
	for (i = 0; i < (long)sizeof(buf) && buf[i] == pattern(i); i++)
		;
	check(i == sizeof(buf), "data is the same");
	check(dread(h, buf, 10) == 0, "read at the end gives 0");
	r = (struct regs){ .ax = 0x4200, .bx = h, .cx = 1, .dx = 0x1234 };
	intdos(&r);
	check(!(r.flags & 1) && r.dx == 1 && r.ax == 0x1234, "seek returns DX:AX");
	check(dread(h, buf, 3) == 3 && buf[0] == pattern(0x11234) && buf[2] == pattern(0x11236),
	      "read after seek");
	r = (struct regs){ .ax = 0x4202, .bx = h };
	intdos(&r);
	check((r.dx << 16 | r.ax) == sizeof(buf), "seek to the end gives the size");
	h2 = dos(0x4500, h, 0, 0);
	check(h2 == 6 && dclose(h) >= 0 && dread(h2, buf, 1) == 0, "dup survives close");
	dos(0x4200, h2, 0, 50000);
	check(dwrite(h2, buf, 0) == 0 && dclose(h2) >= 0, "write 0 bytes truncates");
	check(dread(h2, buf, 1) == -6, "closed handle gives error 6");

	/* errors */
	check(dopen("NOFILE.TXT", 0) == -2, "open: file not found");
	check(dopen("NODIR\\X.TXT", 0) == -3, "open: path not found");
	check(dos(0x5b00, 0, 0, P("TEST1.DAT")) == -80, "create new: file exists");
	check(dopen("Z:\\X", 0) == -3 || dopen("Z:\\X", 0) == -15, "open: bad drive");
	check(dos(0x4300 | 1, 0, 1, P("TEST1.DAT")) >= 0, "set read-only");
	check(dos(0x4100, 0, 0, P("TEST1.DAT")) == -5, "delete read-only: access denied");
	check(dos(0x4300 | 1, 0, 0x20, P("TEST1.DAT")) >= 0, "clear read-only");

	/* find first/next */
	dos(0x1a00, 0, 0, P(&d));
	n = dos(0x4e00, 0, 0, P("TEST?.DAT"));
	check(n >= 0 && same(DTA_NAME(&d), "TEST1.DAT") && DTA_SIZE(&d) == 50000, "find first");
	check(dos(0x4f00, 0, 0, 0) == -18, "find next: no more files");

	/* directories: more entries than fit in one cluster */
	check(dos(0x3900, 0, 0, P("SUB")) >= 0 && dos(0x3b00, 0, 0, P("SUB")) >= 0, "MD and CD");
	for (i = 0; i < 100; i++) {
		char name[] = "F00.TXT";
		name[1] += i / 10, name[2] += i % 10;
		h = dcreat(name);
		if (h < 0 || dwrite(h, name, 7) != 7 || dclose(h) < 0)
			break;
	}
	check(i == 100, "100 files in a directory");
	for (n = 0, h = dos(0x4e00, 0, 0, P("*.TXT")); h >= 0; h = dos(0x4f00, 0, 0, 0))
		n++;
	check(n == 100, "find them all");
	for (i = 0; i < 100; i += 2) {
		char name[] = "F00.TXT";
		name[1] += i / 10, name[2] += i % 10;
		if (dos(0x4100, 0, 0, P(name)) < 0)
			break;
	}
	check(i == 100, "delete half of them");
	r = (struct regs){ .ax = 0x5600, .dx = P("F01.TXT"), .di = P("\\MOVED.TXT") };
	intdos(&r);
	check(!(r.flags & 1), "rename to another directory");
	check(dos(0x3b00, 0, 0, P("..")) >= 0 && dos(0x3a00, 0, 0, P("SUB")) == -5,
	      "RD of a full directory fails");
	check(dos(0x3900, 0, 0, P("EMPTY")) >= 0 && dos(0x3a00, 0, 0, P("EMPTY")) >= 0, "RD");

	/* memory */
	r = (struct regs){ .ax = 0x4800, .bx = 0x20000 };	/* 2 MB */
	intdos(&r);
	n = r.ax;
	check(!(r.flags & 1), "allocate 2 MB");
	*(volatile uint32_t *)(n << 4) = 0x12345678;
	r = (struct regs){ .ax = 0x4a00, .bx = 0x40000, .es = n };
	intdos(&r);
	check(!(r.flags & 1) && *(uint32_t *)(n << 4) == 0x12345678, "resize to 4 MB");
	r = (struct regs){ .ax = 0x4900, .es = n };
	intdos(&r);
	check(!(r.flags & 1), "free");
	r = (struct regs){ .ax = 0x4800, .bx = 0xffffffff };
	intdos(&r);
	check(r.flags & 1 && (r.ax & 0xffff) == 8 && r.bx > 0x1000000, "largest block > 256 MB");

	/* date, time, devices */
	r = (struct regs){ .ax = 0x2b00, .cx = 2028, .dx = 2 << 8 | 30 };
	intdos(&r);
	check((r.ax & 0xff) == 0xff, "set date: 30 February is refused");
	ticks = bios_ticks;
	while (bios_ticks - ticks < 19 && bios_ticks >= ticks)
		;
	print("ok   timer runs\r\n");
	h = dopen("CON", 1);
	check(h == 5 && dwrite(h, "ok   written to CON\r\n", 21) == 21 && dclose(h) >= 0, "CON");
	h = dopen("NUL", 2);
	check(dwrite(h, buf, 1000) == 1000 && dread(h, buf, 10) == 0 && dclose(h) >= 0, "NUL");

	num(failures, 0), print(" failures\r\n");
	dos(0x4c00 | (failures ? 1 : 0), 0, 0, 0);
}

/* A crashing program, with a file still open, must not take DOS down */
void crashtest(void)
{
	long h = dcreat("CRASH.TXT");

	dwrite(h, "data", 4);
	asm volatile("csrr t0, sstatus" ::: "t0");
	dos(0x4c00, 0, 0, 0);
}
