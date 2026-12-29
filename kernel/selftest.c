// SPDX-License-Identifier: GPL-2.0-or-later
/* Step 1 test programs. They run in U-mode and use only INT 21h; to be replaced by
 * real programs from disk once there is a loader. */
#include "kernel.h"
#include "selftest.h"

struct regs { uint64_t ax, bx, cx, dx, flags; };

static void intdos(struct regs *r)
{
	register uint64_t a0 asm("a0") = r->ax;
	register uint64_t a1 asm("a1") = r->bx;
	register uint64_t a2 asm("a2") = r->cx;
	register uint64_t a3 asm("a3") = r->dx;
	register uint64_t a6 asm("a6");
	register uint64_t a7 asm("a7") = 0x21;

	asm volatile("ecall" : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3), "=r"(a6)
		     : "r"(a7) : "memory");
	*r = (struct regs){ a0, a1, a2, a3, a6 };
}

static uint64_t dos(unsigned ax, uint64_t dx)
{
	struct regs r = { .ax = ax, .dx = dx };

	intdos(&r);
	return r.ax;
}

static void print(const char *s) { dos(0x0900, (uint64_t)s); }

static void print2(unsigned v)
{
	dos(0x0200, '0' + v / 10 % 10);
	dos(0x0200, '0' + v % 10);
}

void test_hello(void)
{
	static uint8_t line[2 + 80] = { 80 };
	static const char msg[] = "Written with function 40h\r\n";
	struct regs r;

	print("Hello from a RISC-V DOS program!\r\n$");
	r = (struct regs){ .ax = 0x4000, .bx = 1, .cx = sizeof(msg) - 1, .dx = (uint64_t)msg };
	intdos(&r);
	print(r.ax == sizeof(msg) - 1 && !r.flags ? "40h ok\r\n$" : "40h FAILED\r\n$");
	r = (struct regs){ .ax = 0x4000, .bx = 9, .cx = 1, .dx = (uint64_t)msg };
	intdos(&r);
	print(r.ax == 6 && r.flags == 1 ? "bad handle ok\r\n$" : "bad handle FAILED\r\n$");
	print("What is your name? $");
	dos(0x0a00, (uint64_t)line);
	print("\r\nHello, $");
	line[2 + line[1]] = '$';
	print((char *)line + 2);
	r = (struct regs){ .ax = 0x2c00 };
	intdos(&r);
	print("! Time since boot: $");
	print2(r.cx >> 8), print(":$"), print2(r.cx & 0xff), print(":$"), print2(r.dx >> 8);
	print("\r\n$");
	dos(0x4c2a, 0);
}

/* A crashing program must not take DOS down */
void test_crash(void)
{
	asm volatile("csrr t0, sstatus" ::: "t0");
	dos(0x4c00, 0);
}
