#pragma once
#include <sys/types.h>
#define S_IWRITE 0200
#define S_IREAD 0400
#define S_IFMT 0170000
#define S_IFDIR 0040000
#define S_IFCHR 0020000
#define S_IFREG 0100000
#define S_ISDIR(m) (((m) & S_IFMT) == S_IFDIR)
#define S_ISCHR(m) (((m) & S_IFMT) == S_IFCHR)
#define S_ISREG(m) (((m) & S_IFMT) == S_IFREG)
struct stat {
	int st_dev, st_ino, st_nlink, st_uid, st_gid, st_rdev;	/* st_dev: drive, 0 = A: */
	mode_t st_mode;
	off_t st_size;
	time_t st_atime, st_mtime, st_ctime;	/* all three: the last change */
};
int stat(const char *name, struct stat *st);
int fstat(int fd, struct stat *st);
int mkdir(const char *dir, ...);	/* a mode is ignored */
