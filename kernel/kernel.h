/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

/* Saved registers of a trap; layout is fixed by entry.S */
struct frame {
	uint64_t ra, sp, gp, tp, t0, t1, t2, s0, s1;
	uint64_t a0, a1, a2, a3, a4, a5, a6, a7;
	uint64_t s2, s3, s4, s5, s6, s7, s8, s9, s10, s11, t3, t4, t5, t6;
	uint64_t sepc, sstatus, scause, stval, pad;
};
_Static_assert(sizeof(struct frame) == 288, "entry.S FRAME");

#define csr_read(r) ({ uint64_t v_; asm volatile("csrr %0, " #r : "=r"(v_)); v_; })
#define csr_set(r, v) asm volatile("csrs " #r ", %0" :: "r"((uint64_t)(v)))
#define csr_clear(r, v) asm volatile("csrc " #r ", %0" :: "r"((uint64_t)(v)))
#define SSTATUS_SIE 2
#define SSTATUS_SPP 0x100
#define SIE_STIE 0x20

/* freedos/kernel/kernel/riscv/support.c */
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);

/* entry.S */
long run_user(void (*entry)(void), void *user_sp);
_Noreturn void user_exit(long code);

/* console.c */
void con_putc(int c);
int con_poll(void);		/* next key, or -1 */
int con_getc(void);		/* wait for a key */
void kprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* sbi.c */
void sbi_set_timer(uint64_t when);
long sbi_base(long fid);
_Noreturn void reboot(void);

/* fdt.c */
struct bootinfo {
	const char *model, *args;
	uint64_t mem_base, mem_size;
	uint64_t initrd, initrd_end;	/* the RAM disk, from booti's 2nd argument */
};
int fdt_scan(const void *fdt, struct bootinfo *bi);

/* ramdisk.c */
int ramdisk_init(uint64_t start, uint64_t end);	/* returns the number of disks */
void ramdisk_dump_changes(void);

/* user.c: programs that are part of the kernel */
void shell(void);
void selftest(void);
void crashtest(void);

/* trap.c */
#define TICKS_PER_DAY 0x1800B0
extern volatile uint32_t bios_ticks;	/* 18.2 Hz, like 0040:006C */
extern volatile uint32_t bios_days;
void timer_init(void);

