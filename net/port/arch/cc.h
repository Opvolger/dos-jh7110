/* SPDX-License-Identifier: GPL-2.0-or-later */
/* lwIP: the compiler and the C library */
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h>
#define BYTE_ORDER LITTLE_ENDIAN
#define LWIP_NO_LIMITS_H 1
#define LWIP_NO_UNISTD_H 1
#define SSIZE_MAX 0x7fffffffffffffffL
#define LWIP_PLATFORM_DIAG(x) do { printf x; } while (0)
#define LWIP_PLATFORM_ASSERT(x) do { printf("lwIP: %s\n", x); exit(3); } while (0)
unsigned net_random(void);
#define LWIP_RAND() net_random()
