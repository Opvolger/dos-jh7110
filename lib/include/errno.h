/* SPDX-License-Identifier: GPL-2.0-or-later */
#pragma once
/* the values are DOS error codes where there is one */
extern int errno;
#define EINVFNC 1
#define ENOENT 2
#define ENOFILE 2
#define ENOPATH 3
#define EMFILE 4
#define EACCES 5
#define EBADF 6
#define ENOMEM 8
#define EINVAL 19
#define E2BIG 20
#define ENOEXEC 21
#define ENODEV 15
#define EISDIR 22		/* never set: DOS gives EACCES for a directory */
#define EDOM 33
#define ERANGE 34
#define EEXIST 80
#define _doserrno errno
