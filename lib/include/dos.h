/* SPDX-License-Identifier: GPL-2.0-or-later */
/* DOS on RISC-V. A "segment" is a 32-bit paragraph number: address = segment * 16 + offset. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define far
#define _far
#define __far
#define near
#define huge
#define interrupt

#define MK_FP(seg, ofs) ((void *)(((uintptr_t)(uint32_t)(seg) << 4) + (uintptr_t)(uint32_t)(ofs)))
#define FP_SEG(p) ((uint32_t)((uintptr_t)(p) >> 4))
#define FP_OFF(p) ((uint32_t)((uintptr_t)(p) & 15))

/* Program segment prefix, the RISC-V layout (freedos/kernel/hdr/process.h) */
struct __attribute__((packed)) psp {
	uint16_t exit;
	uint32_t end;			/* paragraph after the memory of the program */
	void *int22, *int23, *int24;
	uint32_t parent;
	uint8_t files[20];
	uint32_t env;			/* paragraph of the environment */
	void *stack;
	uint16_t max_files;
	uint8_t *file_table;
	void *prev;
	uint16_t dos_version;
	uint8_t fill[6];
	uint8_t fcb1[16], fcb2[20];
	uint8_t tail[128];		/* length, text, '\r' */
};
_Static_assert(offsetof(struct psp, tail) == 0x80, "psp");

extern uint32_t _psp;			/* segment of our PSP */
#define _psp_ptr ((struct psp *)MK_FP(_psp, 0))
extern unsigned char _osmajor, _osminor;

/* Registers for an INT, 32 bits each. Pointers are segment:offset pairs, as on x86. */
union REGPACK {
	struct { uint32_t ax, bx, cx, dx, bp, si, di, ds, es, flags; } x;
	struct {
		uint8_t al, ah, _a[2], bl, bh, _b[2], cl, ch, _c[2], dl, dh, _d[2];
	} h;
};
void intr(int nr, union REGPACK *r);
#define CARRY 1
#define ZERO 0x40

/* The INT itself: registers of 64 bits, pointers are plain addresses (DS:DX is dx) */
struct dosregs { uint64_t ax, bx, cx, dx, si, di, flags, ds, es; };
void int_call(int nr, struct dosregs *r);
/* INT 21h; returns AX, or sets errno and returns -1 */
long dos_call(unsigned ax, uint64_t bx, uint64_t cx, uint64_t dx);

/* INT 23h/24h handlers are functions; Ctrl-C handler: return 0 to go on, 1 to end the program */
void *_dos_getvect(int nr);
void _dos_setvect(int nr, void *f);
#define getvect _dos_getvect
#define setvect _dos_setvect

#define FA_NORMAL 0
#define FA_RDONLY 1
#define FA_HIDDEN 2
#define FA_SYSTEM 4
#define FA_LABEL 8
#define FA_DIREC 16
#define FA_ARCH 32
#define MAXPATH 80
#define MAXDRIVE 3
#define MAXDIR 66
#define MAXFILE 9
#define MAXEXT 5

struct __attribute__((packed)) ffblk {
	char ff_reserved[21];
	char ff_attrib;
	uint16_t ff_ftime, ff_fdate;
	uint32_t ff_fsize;
	char ff_name[13];
};
int findfirst(const char *path, struct ffblk *ff, int attr);
int findnext(struct ffblk *ff);
void *getdta(void);
void setdta(void *dta);
int getdisk(void);
int setdisk(int drive);
int getcurdir(int drive, char *dir);
int _chmod(const char *name, int set, ...);

struct dosdate_t { uint8_t day, month; uint16_t year; uint8_t dayofweek; };
struct dostime_t { uint8_t hour, minute, second, hsecond; };
void _dos_getdate(struct dosdate_t *d);
unsigned _dos_setdate(struct dosdate_t *d);
void _dos_gettime(struct dostime_t *t);
unsigned _dos_settime(struct dostime_t *t);
unsigned _dos_getftime(int fd, unsigned *date, unsigned *time);
unsigned _dos_setftime(int fd, unsigned date, unsigned time);
struct diskfree_t { unsigned total_clusters, avail_clusters, sectors_per_cluster, bytes_per_sector; };
unsigned _dos_getdiskfree(unsigned drive, struct diskfree_t *d);

uint32_t bios_ticks(void);		/* 18.2 Hz */
void delay(unsigned ms);
void sound(unsigned hz);		/* no speaker: does nothing */
void nosound(void);

_Noreturn void _dos_exit(int code);
