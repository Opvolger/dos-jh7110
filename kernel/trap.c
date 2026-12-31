// SPDX-License-Identifier: GPL-2.0-or-later
#include "kernel.h"
#include "riscv.h"		/* FreeDOS */
#include "usb.h"

#define TICK ((TIMER_HZ * 65536ull / TIMER_PARTS + 1193182 / 2) / 1193182)	/* 18.2065 Hz */

volatile uint32_t bios_ticks, bios_days;
static uint64_t next_tick;

void timer_init(void)
{
	next_tick = csr_read(time) + TICK;
	sbi_set_timer(next_tick);
	csr_set(sie, SIE_STIE);
}

/* ---- the interrupt controller ---- */

#define PLIC PLIC_BASE
static uint64_t context;		/* S-mode of this hart */
static volatile uint32_t *claim;

void plic_init(uint64_t hart)
{
	context = PLIC_CONTEXT(hart);
	claim = (volatile uint32_t *)(PLIC + 0x200004 + 0x1000 * context);
	for (int i = 0; i < PLIC_WORDS; i++)
		*(volatile uint32_t *)(PLIC + 0x2000 + 0x80 * context + 4 * i) = 0;
	*(volatile uint32_t *)(PLIC + 0x200000 + 0x1000 * context) = 0;	/* threshold */
	csr_set(sie, SIE_SEIE);
}

static volatile uint32_t *enable_word(unsigned irq)
{
	return (volatile uint32_t *)(PLIC + 0x2000 + 0x80 * context + irq / 32 * 4);
}

void irq_enable(unsigned irq)
{
	*(volatile uint32_t *)(PLIC + 4 * irq) = 1;	/* priority */
	*enable_word(irq) |= 1u << irq % 32;
}

static void device_interrupt(void)
{
	static unsigned useless;
	unsigned irq = *claim;
	int ok = 0;

	if (irq == UART_IRQ)
		ok = uart_interrupt();
	else if (irq)
		ok = board_interrupt(irq);
	if (irq)
		*claim = irq;
	useless = ok ? 0 : useless + 1;
	if (useless == 10000) {		/* never hang on this: go on without this interrupt */
		useless = 0;
		*enable_word(irq) &= ~(1u << irq % 32);
		kprintf("Interrupt %u does not stop, polling\n", irq);
	}
}

static const char *const causes[] = {
	"instruction misaligned", "instruction access fault", "illegal instruction",
	"breakpoint", "load misaligned", "load access fault", "store misaligned",
	"store access fault", "INT call", "supervisor call",
};

/*
 * INT 21h: a0..a5 = AX BX CX DX SI DI. Pointers are flat addresses in those registers.
 * The results come back in the same registers, a6 = flags. When DOS returns a pointer
 * in ES:BX or DS:SI, t0 = DS and t1 = ES: paragraph numbers, address = t1 * 16 + a1.
 */
static struct call {
	struct frame *f;
	uint64_t point[14];		/* to start this call again, after ^C */
} *current;

static void int21(struct frame *f)
{
	struct call c = { .f = f }, *old = current;

	current = &c;
	save_point(c.point);
	unsigned long r[R_COUNT] = {
		[R_AX] = f->a0, [R_BX] = f->a1, [R_CX] = f->a2, [R_DX] = f->a3,
		[R_SI] = f->a4, [R_DI] = f->a5, [R_BP] = f->s0,
	};

	/* functions 49h and 4Ah get a segment in ES */
	if ((f->a0 >> 8 & 0xff) == 0x49 || (f->a0 >> 8 & 0xff) == 0x4a)
		r[R_ES] = f->t1;
	dos_int21(r);
	current = old;
	f->a0 = r[R_AX], f->a1 = r[R_BX], f->a2 = r[R_CX], f->a3 = r[R_DX];
	f->a4 = r[R_SI], f->a5 = r[R_DI], f->a6 = r[R_FLAGS];
	f->t0 = r[R_DS], f->t1 = r[R_ES];
}

/* INT 23h: a function of the program, that returns 0 to go on or 1 to end the program */
#define HANDLER_DONE 0x123		/* "INT" number that user_return in entry.S uses */
static int in_handler, handler_done;

void break_handler(void *handler)
{
	struct call *c = current;

	in_handler++;
	handler_done = 0;
	user_run((uint64_t)handler, (c->f->sp - 256) & ~15ul, NULL);
	in_handler--;
	if (!handler_done)		/* it did not return: it ended the program itself */
		user_exit();
	current = c;
	if (handler_done == 1)
		jump_back(c->point);
}

void trap(struct frame *f)
{
	int from_user = !(f->sstatus & SSTATUS_SPP);

	if (f->scause == (1ull << 63 | 5)) {
		static unsigned parts;

		next_tick += TICK;
		sbi_set_timer(next_tick);
		if (++parts < TIMER_PARTS) {	/* more often than DOS wants, for USB and sound */
			usb_poll();
			sound_tick();
			return;
		}
		parts = 0;
		if (++bios_ticks >= TICKS_PER_DAY)
			bios_ticks = 0, bios_days++;
		screen_tick();
		sound_tick();
		usb_poll();
		net_tick();
		if (from_user)
			key_restart();
		return;
	}
	if (f->scause == (1ull << 63 | 9)) {
		device_interrupt();
		return;
	}
	if (f->scause == 8) {		/* ecall from a program: a7 = interrupt number */
		f->sepc += 4;
		if (f->a7 == 0x21) {
			int21(f);
			return;
		}
		if (f->a7 == 0x1a && (f->a0 >> 8 & 0xff) == 0) {	/* get the timer ticks */
			f->a0 = 0;
			f->a2 = bios_ticks >> 16, f->a3 = bios_ticks & 0xffff;
			return;
		}
		if (f->a7 == 0x1a && (f->a0 >> 8 & 0xff) == 0xf0) {	/* new: microseconds since the start */
			f->a0 = csr_read(time) / TIMER_US;
			return;
		}
		if (f->a7 == 0x15 && (f->a0 >> 8 & 0xff) == 0x86) {	/* wait CX:DX microseconds */
			uint64_t end = csr_read(time) + ((f->a2 & 0xffff) << 16 | (f->a3 & 0xffff)) * TIMER_US;

			csr_set(sstatus, SSTATUS_SIE);
			while (csr_read(time) < end)
				;
			csr_clear(sstatus, SSTATUS_SIE);
			f->a6 = 0;
			return;
		}
		if (f->a7 == 0x15 && (f->a0 >> 8 & 0xff) == 0xf0) {	/* new: about the CPU and the board */
			sysinfo_get(f);
			return;
		}
		if (f->a7 == 0x20) {	/* same as function 00h */
			f->a0 = 0;
			int21(f);
		}
		switch (f->a7) {
		case 0x10:
			int10(f);
			return;
		case 0x16:
			int16(f);
			return;
		case 0x33:
			int33(f);
			return;
		case 0x60:
			int60(f);
			return;
		case 0x66:
			int66(f);
			return;
		case 0x19:
			restart();
		case 0x28:		/* DOS is idle */
		case 0x2f:		/* nothing is installed: AL stays 0 */
			f->a6 = 0;
			return;
		case 0x29:
			con_putc(f->a0);
			return;
		case HANDLER_DONE:
			if (in_handler) {
				handler_done = f->a0 ? 2 : 1;
				user_exit();
			}
		}
		kprintf("\nUnsupported INT %02lxh\n", f->a7);
		dos_abort();
	}

	if (video_graphics())
		video_mode(3, 0);
	kprintf("\n%s: %s (scause %lx) at %lx, address %lx\n",
		from_user ? "Program error" : "KERNEL PANIC",
		f->scause < sizeof(causes) / sizeof(*causes) ? causes[f->scause] : "trap",
		f->scause, f->sepc, f->stval);
	kprintf("ra %lx sp %lx a0 %lx a1 %lx a2 %lx a3 %lx a7 %lx\n",
		f->ra, f->sp, f->a0, f->a1, f->a2, f->a3, f->a7);
	if (from_user)
		dos_abort();
	kprintf("Press a key to reboot\n");
	con_getc();
	reboot();
}
