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
#define SIE_SEIE 0x200

/* freedos/kernel/kernel/riscv/support.c */
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);

/* console.c */
void uart_put(int c);
int uart_get(void);		/* next byte, or -1 */
void uart_init(uint64_t hart);
void uart_interrupt(void);
extern int con_raw;		/* kprintf writes straight to the serial port */
void kprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* bios.c: the screen and the keyboard */
void con_putc(int c);
int con_peek(void);		/* next key, or -1; does not take it */
int con_getc(void);		/* wait for a key */
void int10(struct frame *f);
void int16(struct frame *f);

void screen_update(int now);
void screen_tick(void);		/* from the clock interrupt */

/* video.c: the HDMI screen */
void video_init(void);
void video_text(const uint16_t *cells, int cursor);
void video_mode(int graphics, int keep);
int video_graphics(void);
int video_int10(struct frame *f);
extern const uint8_t font[256][16];

/* entry.S */
__attribute__((returns_twice)) int save_point(uint64_t *buf);		/* returns 0, and 1 after jump_back */
_Noreturn void jump_back(uint64_t *buf);

/* main.c */
_Noreturn void restart(void);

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
int ramdisk_init(uint64_t start, uint64_t end);	/* returns 0 if there is none */
int ramdisk_rw(int write, uint32_t lba, void *buf, uint32_t count);
void ramdisk_dump_changes(void);

/* nvme.c; functions return 0 if ok */
int nvme_init(void);
int nvme_rw(int write, uint64_t lba, void *buf, uint32_t count);
void nvme_shutdown(void);

/* disk.c */
unsigned int disk_init(uint64_t ram_start, uint64_t ram_end);	/* returns the drives: bit 0 = A: */

/* trap.c */
#define TICKS_PER_DAY 0x1800B0
extern volatile uint32_t bios_ticks;	/* 18.2 Hz, like 0040:006C */
extern volatile uint32_t bios_days;
void timer_init(void);

