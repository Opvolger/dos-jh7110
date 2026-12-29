/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
typedef unsigned long jmp_buf[26];
int setjmp(jmp_buf env) __attribute__((returns_twice));
_Noreturn void longjmp(jmp_buf env, int value);
