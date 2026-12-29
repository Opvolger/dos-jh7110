/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <stdint.h>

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
_Static_assert(__builtin_offsetof(struct psp, tail) == 0x80, "psp");

extern struct psp *_psp;

_Noreturn void _dos_exit(int code);
