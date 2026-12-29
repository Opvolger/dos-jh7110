/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_ACCMODE 3
#define O_CREAT 0x100
#define O_TRUNC 0x200
#define O_EXCL 0x400
#define O_APPEND 0x800
#define O_TEXT 0x4000		/* no effect: read() and write() never change the data */
#define O_BINARY 0x8000
int open(const char *name, int flags, ...);
int creat(const char *name, int mode);
