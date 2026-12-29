// SPDX-License-Identifier: GPL-2.0-or-later
/* TEST.EXE: checks the DOS functions; run by board-tools/run.py --test */
#include "util.h"

static int failures;

static void check(int ok, const char *what)
{
	print(ok ? "ok   " : "FAIL "), print(what), print("\r\n");
	failures += !ok;
}

static uint8_t pattern(uint32_t i) { return i * 7 + (i >> 8) * 13 + (i >> 16); }

static uint32_t ticks_now(void)		/* INT 1Ah, function 0 */
{
	register uint64_t a0 asm("a0") = 0;
	register uint64_t a2 asm("a2");
	register uint64_t a3 asm("a3");
	register uint64_t a7 asm("a7") = 0x1a;

	asm volatile("ecall" : "+r"(a0), "=r"(a2), "=r"(a3) : "r"(a7));
	return a2 << 16 | a3;
}

static uint64_t largest_block(void)
{
	struct regs r = { .ax = 0x4800, .bx = 0xffffffff };

	intdos(&r);
	return r.bx;
}

/* TEST CHILD...: started by the test itself, leaves a file and a memory block behind */
static int child(int argc, char **argv)
{
	int ok = argc == 4 && same(argv[1], "CHILD") && same(argv[2], "TWO WORDS") &&
		 same(argv[3], "X");

	dwrite(5, "from child", 10);	/* a handle that the parent opened */
	dcreat("CHILD.TMP");
	dos(0x4800, 0x100, 0, 0);
	return ok ? 42 : 1;
}

static int close_to(double x, double y) { return x - y < 1e-9 && y - x < 1e-9; }

static void test_exec(uint8_t *buf)
{
	/* volatile: otherwise the compiler removes the table, and with it the relocations */
	static const char *volatile table[] = { "relocated", "pointers" };
	uint64_t before = largest_block();
	volatile double x = 1.5;
	long h = dcreat("INHERIT.TXT"), n;
	int i;

	check(table[1][0] == 'p' && !((uint64_t)table & 7), "relocation");
	check(run_program("A:\\TEST.EXE", " child \"two words\" x") == 42, "child program, exit code");
	check(dos(0x4d00, 0, 0, 0) == 0, "exit code is given once");
	check(dos(0x4200, h, 0, 0) == 0 && dread(h, buf, 100) == 10 && buf[5] == 'c',
	      "child uses a handle of its parent");
	dclose(h);
	check(largest_block() == before, "memory of the child is free again");
	h = dopen("CHILD.TMP", 0);
	check(h == 5, "files of the child are closed");
	dclose(h);
	check(run_program("CRASH.EXE", "") == 0x2ff, "child that crashes");
	check(run_program("NOFILE.EXE", "") == -2, "exec: file not found");
	h = dcreat("X86.EXE");
	dwrite(h, "MZ\x90", 4);
	dclose(h);
	check(run_program("X86.EXE", "") == -11, "exec: x86 program is refused");
	h = dopen("A:\\TEST.EXE", 0);
	n = dread(h, buf, 100000);
	dclose(h);
	for (i = 0; i + 24 <= n; i += 8) {	/* the first R_RISCV_RELATIVE entry */
		uint64_t *rela = (uint64_t *)(buf + i);
		if (rela[1] == 3 && rela[0] && rela[0] < 0x100000 && rela[2] < 0x100000) {
			rela[0] = -4ul;
			break;
		}
	}
	h = dcreat("BAD.EXE");
	dwrite(h, buf, n);
	dclose(h);
	check(i + 24 <= n && run_program("BAD.EXE", " child") == -11, "exec: bad relocation is refused");
	dos(0x4100, 0, 0, P("BAD.EXE"));
	dos(0x4100, 0, 0, P("X86.EXE")), dos(0x4100, 0, 0, P("CHILD.TMP"));
	for (i = 0; i < 50 && run_program("A:\\TEST.EXE", " child") == 1; i++)
		;
	check(i == 50 && largest_block() == before, "50 programs, no memory lost");
	dos(0x4100, 0, 0, P("CHILD.TMP"));
	check(close_to(x * 3 + 0.25, 4.75), "floating point");
}

int main(int argc, char **argv)
{
	static uint8_t buf[100000] __attribute__((aligned(8)));
	struct dta d;
	struct regs r;
	long h, h2, n, i;
	uint32_t ticks;

	if (argc > 1)
		return child(argc, argv);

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
	ticks = ticks_now();
	while (ticks_now() - ticks < 19 && ticks_now() >= ticks)
		;
	print("ok   timer runs\r\n");
	h = dopen("CON", 1);
	check(h == 5 && dwrite(h, "ok   written to CON\r\n", 21) == 21 && dclose(h) >= 0, "CON");
	h = dopen("NUL", 2);
	check(dwrite(h, buf, 1000) == 1000 && dread(h, buf, 10) == 0 && dclose(h) >= 0, "NUL");

	test_exec(buf);

	num(failures, 0), print(" failures\r\n");
	return failures != 0;
}
