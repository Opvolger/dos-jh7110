// SPDX-License-Identifier: GPL-2.0-or-later
/* Files and directories through handles */
#include <dos.h>
#include <errno.h>
#include <io.h>
#include <process.h>
#include <stdarg.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define P(p) ((uint64_t)(p))

int creat(const char *name, int mode)
{
	(void)mode;
	return dos_call(0x3c00, 0, 0, P(name));
}

int open(const char *name, int flags, ...)
{
	int fd;

	if (flags & O_CREAT && flags & O_EXCL)
		return dos_call(0x5b00, 0, 0, P(name));
	fd = flags & O_CREAT && flags & O_TRUNC ? -1 : dos_call(0x3d00 | (flags & 3), 0, 0, P(name));
	if (fd < 0 && flags & O_CREAT && (flags & O_TRUNC || errno == ENOENT))
		return creat(name, 0);
	if (fd >= 0 && flags & O_TRUNC)
		write(fd, "", 0);
	if (fd >= 0 && flags & O_APPEND)
		lseek(fd, 0, SEEK_END);
	return fd;
}

long read(int fd, void *buf, size_t n) { return dos_call(0x3f00, fd, n, P(buf)); }
long write(int fd, const void *buf, size_t n) { return dos_call(0x4000, fd, n, P(buf)); }
int close(int fd) { return dos_call(0x3e00, fd, 0, 0) < 0 ? -1 : 0; }

long lseek(int fd, long pos, int whence)
{
	struct dosregs r = { .ax = 0x4200 | whence, .bx = fd, .cx = pos >> 16 & 0xffff,
			     .dx = pos & 0xffff };

	int_call(0x21, &r);
	if (r.flags & CARRY) {
		errno = r.ax & 0xffff;
		return -1;
	}
	return (r.dx & 0xffff) << 16 | (r.ax & 0xffff);
}

long filelength(int fd)
{
	long pos = lseek(fd, 0, SEEK_CUR), size;

	if (pos < 0)
		return -1;
	size = lseek(fd, 0, SEEK_END);
	lseek(fd, pos, SEEK_SET);
	return size;
}

int dup(int fd) { return dos_call(0x4500, fd, 0, 0); }
int dup2(int fd, int to) { return dos_call(0x4600, fd, to, 0) < 0 ? -1 : 0; }

int isatty(int fd)
{
	struct dosregs r = { .ax = 0x4400, .bx = fd };

	int_call(0x21, &r);
	return !(r.flags & CARRY) && r.dx & 0x80;
}

int unlink(const char *name) { return dos_call(0x4100, 0, 0, P(name)) < 0 ? -1 : 0; }
int remove(const char *name) { return unlink(name); }

int access(const char *name, int mode)
{
	int attr = _chmod(name, 0);

	if (attr >= 0 && mode & 2 && attr & FA_RDONLY) {
		errno = EACCES;
		return -1;
	}
	return attr < 0 ? -1 : 0;
}

int rename(const char *from, const char *to)
{
	struct dosregs r = { .ax = 0x5600, .dx = P(from), .di = P(to) };

	int_call(0x21, &r);
	if (r.flags & CARRY) {
		errno = r.ax & 0xffff;
		return -1;
	}
	return 0;
}

int chdir(const char *dir) { return dos_call(0x3b00, 0, 0, P(dir)) < 0 ? -1 : 0; }
int rmdir(const char *dir) { return dos_call(0x3a00, 0, 0, P(dir)) < 0 ? -1 : 0; }
int mkdir(const char *dir, ...) { return dos_call(0x3900, 0, 0, P(dir)) < 0 ? -1 : 0; }

/* drive: 0 = current, 1 = A: */
char *_getdcwd(int drive, char *buf, int size)
{
	char b[70] = "A:\\";

	b[0] += drive ? drive - 1 : getdisk();
	if (getcurdir(drive, b + 3) < 0)
		return NULL;
	if (buf && (int)strlen(b) >= size) {
		errno = ERANGE;
		return NULL;
	}
	return buf ? strcpy(buf, b) : strdup(b);
}

char *getcwd(char *buf, int size) { return _getdcwd(0, buf, size); }

int spawn_cmdline(const char *program, const char *args)
{
	struct { uint32_t env, reserved; const void *tail, *fcb1, *fcb2, *sp, *pc; } eb = { 0 };
	char tail[129];
	size_t n = strlen(args);

	if (n > 126) {
		errno = E2BIG;
		return -1;
	}
	tail[0] = n;
	memcpy(tail + 1, args, n);
	tail[1 + n] = '\r';
	eb.tail = tail;
	if (dos_call(0x4b00, P(&eb), 0, P(program)) < 0)
		return -1;
	return dos_call(0x4d00, 0, 0, 0) & 0xff;
}

/* DOS date and time to seconds since 1970 */
static time_t dos_time(unsigned date, unsigned time)
{
	struct tm t = { (time & 31) * 2, time >> 5 & 63, time >> 11 & 31, date & 31,
			(date >> 5 & 15) - 1, (date >> 9 & 127) + 80, 0, 0, 0 };

	return date ? mktime(&t) : 0;
}

int fstat(int fd, struct stat *st)
{
	unsigned date, time;

	memset(st, 0, sizeof(*st));
	st->st_nlink = 1;
	if (isatty(fd)) {
		st->st_mode = S_IFCHR | 0666;
		return 0;
	}
	if (_dos_getftime(fd, &date, &time))
		return -1;
	st->st_mode = S_IFREG | 0666;
	st->st_size = filelength(fd);
	st->st_atime = st->st_mtime = st->st_ctime = dos_time(date, time);
	return 0;
}

int stat(const char *name, struct stat *st)
{
	struct ffblk ff;
	int attr = _chmod(name, 0);

	memset(st, 0, sizeof(*st));
	st->st_nlink = 1;
	st->st_dev = name[0] && name[1] == ':' ? (name[0] | 32) - 'a' : getdisk();
	if (attr < 0)
		return -1;
	if (attr & FA_DIREC) {
		st->st_mode = S_IFDIR | 0777;
		return 0;
	}
	if (findfirst(name, &ff, FA_RDONLY | FA_HIDDEN | FA_SYSTEM) < 0)
		return -1;
	st->st_mode = S_IFREG | (attr & FA_RDONLY ? 0444 : 0666);
	st->st_size = ff.ff_fsize;
	st->st_atime = st->st_mtime = st->st_ctime = dos_time(ff.ff_fdate, ff.ff_ftime);
	return 0;
}
