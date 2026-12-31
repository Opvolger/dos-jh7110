/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include "board.h"		/* kernel/<board>/board.h: addresses and speeds */
#ifndef MAX_W			/* the largest picture */
#define MAX_W 1280
#define MAX_H 1024
#endif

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
#ifndef dma_flush		/* before and after a device uses this memory */
#define dma_flush(p, n) ((void)0)	/* the devices of most boards look in the cache */
#endif
#define SSTATUS_SIE 2
#define SSTATUS_SPP 0x100
#define SIE_STIE 0x20
#define SIE_SEIE 0x200

/* The clock of the CPU, csr_read(time) */
#define TIMER_MS ((uint64_t)TIMER_HZ / 1000)
#define TIMER_US ((uint64_t)TIMER_HZ / 1000000)

/* freedos/kernel/kernel/riscv/support.c */
void *memcpy(void *d, const void *s, size_t n);
void *memset(void *d, int c, size_t n);

/* console.c */
void uart_put(int c);
int uart_get(void);		/* next byte, or -1 */
void uart_init(void);
int uart_interrupt(void);	/* returns 0 if there was nothing to do */
extern int con_raw;		/* kprintf writes straight to the serial port */
void kprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/* bios.c: the text screen */
void con_putc(int c);
void int10(struct frame *f);
void screen_update(int now);
void screen_tick(void);		/* from the clock interrupt */
void screen_idle(void);

/* keyboard.c */
int con_peek(void);		/* next key, or -1; does not take it */
int con_getc(void);		/* wait for a key */
void int16(struct frame *f);
void key_event(int scan, int flags);	/* flags: 1 released, 2 extended (E0), 4 repeat */
int key_lights(void);
void key_restart(void);

/* mouse.c */
void mouse_connected(int yes);
void mouse_event(int dx, int dy, int buttons, int wheel);
void mouse_reset(void);
int mouse_cell(void);
void int33(struct frame *f);

/* video.c: the screen, on the display_... functions of the board */
void video_init(void);
void video_text(const uint16_t *cells, int cursor, int mouse);
int video_mode(int nr, int keep);
int video_graphics(void);	/* number of the graphics mode, or 0 */
void video_tick(void);
int video_works(void);
int video_int10(struct frame *f);
extern const uint8_t font[256][16];

/*
 * The rest of the devices is different on each board: kernel/<board>/, or kernel/stub/ when there is no
 * driver (yet).
 */

/* board.c */
void board_init(void);		/* the first thing, before there is any output */
int board_interrupt(unsigned irq);	/* returns 0 if there was nothing to do */
void board_reset(void);		/* comes back if it does not work; then SBI is tried */

/* the display: a picture in memory, 32 bits per pixel (X8R8G8B8) without space between the lines */
struct display {
	uint64_t *fb;		/* two pixels at a time; NULL: there is no screen */
	int w, h;
};
extern struct display display;
extern const char display_name[];
void display_init(void);	/* 640x480 */
int display_size(int w, int h);	/* at least this size; returns 0 if it fails: then it is 640x480 */
void display_update(int y, int lines);	/* the program or video.c has drawn here */
void display_wait_blank(void);	/* start of the time that the screen is not drawn */

/* sound.c */
void sound_init(void);
void sound_tick(void);
void sound_tone(unsigned hz, unsigned ms);
void sound_stop(void);
void int66(struct frame *f);

/* net.c of the board; without a network the ones in stub/net.c */
extern struct net {
	int present;			/* there is a controller and a PHY */
	unsigned speed;			/* Mbit/s, or 0: no link */
	int duplex;
	uint8_t address[6];
} net;
void net_init(const uint8_t *mac);
void net_tick(void);
void net_stop(void);
int net_send(const void *data, unsigned size);		/* returns 0 if ok */
unsigned net_receive(void *data, unsigned max);		/* the next good frame: its size, or 0. Without data: throw it away */
/* net.c */
void int60(struct frame *f);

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
	const uint8_t *mac;		/* address of Ethernet controller 0, filled in by U-Boot, or NULL */
};
int fdt_scan(const void *fdt, struct bootinfo *bi);	/* fills in the cores in sysinfo too */

/* sysinfo.c: INT 15h AH=F0h. Programs know this layout: only add at the end */
extern struct sysinfo {
	uint64_t memory;		/* bytes of RAM */
	uint64_t hz;			/* measured speed of this core, or 0 */
	uint64_t mvendorid, marchid, mimpid;
	uint64_t hart;			/* the core that DOS runs on */
	uint32_t cores;			/* that can run a system like this one; 0: not in the device tree */
	uint32_t sbi_name, sbi_version;	/* of the firmware: 1 = OpenSBI */
	uint32_t reserved;
	char model[64];			/* of the board */
	char soc[32];			/* BOARD_NAME */
	char compatible[64];		/* the SoC in the device tree ("starfive,jh7110s"), or "" */
	char cpu[64];			/* "compatible" of this core, or "" */
	char isa[512];			/* "riscv,isa" of this core, or "" */
} sysinfo;
void sysinfo_init(uint64_t hart, const struct bootinfo *bi);
void sysinfo_copy(char *d, const char *s, size_t size);
void sysinfo_get(struct frame *f);

/* ramdisk.c */
int ramdisk_init(uint64_t start, uint64_t end);	/* returns 0 if there is none */
int ramdisk_rw(int write, uint32_t lba, void *buf, uint32_t count);
void ramdisk_dump_changes(void);

/* the disk with drive C:, sectors of 512 bytes; functions return 0 if ok */
extern const char storage_name[];
int storage_init(void);
int storage_rw(int write, uint64_t lba, void *buf, uint32_t count);
void storage_stop(void);

/* disk.c */
unsigned int disk_init(uint64_t ram_start, uint64_t ram_end);	/* returns the drives: bit 0 = A: */

/* trap.c */
void plic_init(uint64_t hart);
void irq_enable(unsigned irq);
#define TICKS_PER_DAY 0x1800B0
extern volatile uint32_t bios_ticks;	/* 18.2 Hz, like 0040:006C */
extern volatile uint32_t bios_days;
void timer_init(void);

