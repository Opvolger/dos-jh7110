/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <stddef.h>
#include <sys/types.h>
#ifndef SEEK_SET
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2
#endif
#define F_OK 0
long read(int fd, void *buf, size_t n);
long write(int fd, const void *buf, size_t n);
int close(int fd);
long lseek(int fd, long pos, int whence);
int dup(int fd);
int dup2(int fd, int to);
int isatty(int fd);
int unlink(const char *name);
int access(const char *name, int mode);
int chdir(const char *dir);
int rmdir(const char *dir);
int mkdir(const char *dir, ...);
char *getcwd(char *buf, int size);
_Noreturn void _exit(int code);
