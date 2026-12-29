/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
#include <sys/types.h>
typedef unsigned long clock_t;
#define CLOCKS_PER_SEC 1000
clock_t clock(void);		/* from the 18.2 Hz timer */
time_t time(time_t *t);		/* seconds since 1970, local time */
struct tm { int tm_sec, tm_min, tm_hour, tm_mday, tm_mon, tm_year, tm_wday, tm_yday, tm_isdst; };
struct tm *localtime(const time_t *t);
time_t mktime(struct tm *tm);
