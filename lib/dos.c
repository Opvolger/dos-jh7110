// SPDX-License-Identifier: GPL-2.0-or-later
#include <dos.h>
#include <errno.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>

#define P(p) ((uint64_t)(p))

void int_call(int nr, struct dosregs *r)
{
	register uint64_t a0 asm("a0") = r->ax;
	register uint64_t a1 asm("a1") = r->bx;
	register uint64_t a2 asm("a2") = r->cx;
	register uint64_t a3 asm("a3") = r->dx;
	register uint64_t a4 asm("a4") = r->si;
	register uint64_t a5 asm("a5") = r->di;
	register uint64_t a6 asm("a6");
	register uint64_t a7 asm("a7") = nr;
	register uint64_t t0 asm("t0") = r->ds;
	register uint64_t t1 asm("t1") = r->es;

	asm volatile("ecall" : "+r"(a0), "+r"(a1), "+r"(a2), "+r"(a3), "+r"(a4), "+r"(a5),
		     "=r"(a6), "+r"(t0), "+r"(t1) : "r"(a7) : "memory");
	*r = (struct dosregs){ a0, a1, a2, a3, a4, a5, a6, t0, t1 };
}

long dos_call(unsigned ax, uint64_t bx, uint64_t cx, uint64_t dx)
{
	struct dosregs r = { .ax = ax, .bx = bx, .cx = cx, .dx = dx };

	int_call(0x21, &r);
	if (r.flags & CARRY) {
		errno = r.ax & 0xffff;
		return -1;
	}
	return r.ax;
}

/* Which functions of INT 21h get pointers? The kernel wants plain addresses for those. */
enum { DS_DX = 1, DS_SI = 2, ES_DI = 4, ES_BX = 8 };
static int pointers(unsigned ax)
{
	switch (ax >> 8 & 0xff) {
	case 0x09: case 0x0a: case 0x0f: case 0x10: case 0x11: case 0x12: case 0x13: case 0x14:
	case 0x15: case 0x16: case 0x17: case 0x1a: case 0x21: case 0x22: case 0x23: case 0x24:
	case 0x25: case 0x27: case 0x28: case 0x39: case 0x3a: case 0x3b: case 0x3c: case 0x3d:
	case 0x3f: case 0x40: case 0x41: case 0x43: case 0x4e: case 0x5a: case 0x5b: case 0x69:
		return DS_DX;
	case 0x0c:
		return (ax & 0xff) == 0x0a ? DS_DX : 0;
	case 0x29: case 0x60:
		return DS_SI | ES_DI;
	case 0x38:
		return DS_DX;
	case 0x44:
		return (ax & 0xff) >= 2 && (ax & 0xff) <= 5 ? DS_DX :
		       (ax & 0xff) == 0x0c || (ax & 0xff) == 0x0d ? DS_DX : 0;
	case 0x47: case 0x6c:
		return DS_SI;
	case 0x4b:
		return DS_DX | ES_BX;
	case 0x56:
		return DS_DX | ES_DI;
	case 0x65:
		return (ax & 0xff) >= 0x20 ? DS_DX : ES_DI;
	case 0x73:
		return (ax & 0xff) == 3 ? DS_DX | ES_DI : ES_DI;
	}
	return 0;
}

void intr(int nr, union REGPACK *p)
{
	struct dosregs r = { p->x.ax, p->x.bx, p->x.cx, p->x.dx, p->x.si, p->x.di, 0,
			     p->x.ds, p->x.es };
	int ptr = nr == 0x21 ? pointers(p->x.ax) : 0;
	uint64_t ds = (uint64_t)p->x.ds << 4, es = (uint64_t)p->x.es << 4;

	if (ptr & DS_DX)
		r.dx += ds;
	if (ptr & DS_SI)
		r.si += ds;
	if (ptr & ES_DI)
		r.di += es;
	if (ptr & ES_BX)
		r.bx += es;
	int_call(nr, &r);
	p->x.ax = r.ax, p->x.bx = r.bx, p->x.cx = r.cx, p->x.flags = r.flags;
	p->x.dx = ptr & DS_DX ? r.dx - ds : r.dx;
	p->x.si = ptr & DS_SI ? r.si - ds : r.si;
	p->x.di = ptr & ES_DI ? r.di - es : r.di;
	if (ptr & ES_BX)
		p->x.bx = r.bx - es;
	if (nr == 0x21 && !ptr)		/* a result in DS:SI/DS:BX or ES:BX */
		switch (p->x.ax >> 8 & 0xff) {
		default:
			if (r.ds)
				p->x.ds = r.ds;
			if (r.es)
				p->x.es = r.es;
		}
}

void *_dos_getvect(int nr)
{
	struct dosregs r = { .ax = 0x3500 | nr };

	int_call(0x21, &r);
	return MK_FP(r.es, r.bx);
}

void _dos_setvect(int nr, void *f) { dos_call(0x2500 | nr, 0, 0, P(f)); }

void *getdta(void)
{
	struct dosregs r = { .ax = 0x2f00 };

	int_call(0x21, &r);
	return MK_FP(r.es, r.bx);
}

void setdta(void *dta) { dos_call(0x1a00, 0, 0, P(dta)); }

int findfirst(const char *path, struct ffblk *ff, int attr)
{
	void *old = getdta();
	long rc;

	setdta(ff);
	rc = dos_call(0x4e00, 0, attr, P(path));
	setdta(old);
	return rc < 0 ? -1 : 0;
}

int findnext(struct ffblk *ff)
{
	void *old = getdta();
	long rc;

	setdta(ff);
	rc = dos_call(0x4f00, 0, 0, 0);
	setdta(old);
	return rc < 0 ? -1 : 0;
}

int getdisk(void) { return dos_call(0x1900, 0, 0, 0) & 0xff; }
int setdisk(int drive) { return dos_call(0x0e00, 0, 0, drive) & 0xff; }

int getcurdir(int drive, char *dir)
{
	struct dosregs r = { .ax = 0x4700, .dx = drive, .si = P(dir) };

	int_call(0x21, &r);
	if (r.flags & CARRY) {
		errno = r.ax & 0xffff;
		return -1;
	}
	return 0;
}

int _chmod(const char *name, int set, ...)
{
	struct dosregs r = { .ax = 0x4300 | (set & 1), .dx = P(name) };
	va_list ap;

	va_start(ap, set);
	if (set)
		r.cx = va_arg(ap, int);
	va_end(ap);
	int_call(0x21, &r);
	if (r.flags & CARRY) {
		errno = r.ax & 0xffff;
		return -1;
	}
	return r.cx & 0xffff;
}

void _dos_getdate(struct dosdate_t *d)
{
	struct dosregs r = { .ax = 0x2a00 };

	int_call(0x21, &r);
	*d = (struct dosdate_t){ r.dx, r.dx >> 8, r.cx, r.ax };
}

unsigned _dos_setdate(struct dosdate_t *d)
{
	return dos_call(0x2b00, 0, d->year, d->month << 8 | d->day) & 0xff;
}

void _dos_gettime(struct dostime_t *t)
{
	struct dosregs r = { .ax = 0x2c00 };

	int_call(0x21, &r);
	*t = (struct dostime_t){ r.cx >> 8, r.cx, r.dx >> 8, r.dx };
}

unsigned _dos_settime(struct dostime_t *t)
{
	return dos_call(0x2d00, 0, t->hour << 8 | t->minute, t->second << 8 | t->hsecond) & 0xff;
}

unsigned _dos_getftime(int fd, unsigned *date, unsigned *time)
{
	struct dosregs r = { .ax = 0x5700, .bx = fd };

	int_call(0x21, &r);
	if (r.flags & CARRY)
		return errno = r.ax & 0xffff;
	*date = r.dx & 0xffff, *time = r.cx & 0xffff;
	return 0;
}

unsigned _dos_setftime(int fd, unsigned date, unsigned time)
{
	return dos_call(0x5701, fd, time, date) < 0 ? errno : 0;
}

unsigned _dos_getdiskfree(unsigned drive, struct diskfree_t *d)
{
	struct dosregs r = { .ax = 0x3600, .dx = drive };

	int_call(0x21, &r);
	if ((r.ax & 0xffff) == 0xffff)
		return errno = ENODEV;
	*d = (struct diskfree_t){ r.dx & 0xffff, r.bx & 0xffff, r.ax & 0xffff, r.cx & 0xffff };
	return 0;
}

uint32_t bios_ticks(void)
{
	struct dosregs r = { 0 };

	int_call(0x1a, &r);
	return (r.cx & 0xffff) << 16 | (r.dx & 0xffff);
}

static uint64_t microseconds(void)	/* the clock of the CPU has another speed on each board */
{
	struct dosregs r = { .ax = 0xf000 };

	int_call(0x1a, &r);
	return r.ax;
}

void delay(unsigned ms)
{
	uint64_t start = microseconds();

	while (microseconds() - start < ms * 1000ul)
		;
}

void sound(unsigned hz) { (void)hz; }
void nosound(void) { }

clock_t clock(void) { return bios_ticks() * 10000ul / 182; }

static long days(int y, int m, int d)	/* since 1970; m from 1 */
{
	y -= m <= 2;
	return 365l * y + y / 4 - y / 100 + y / 400 + (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d -
	       719469;
}

time_t mktime(struct tm *t)
{
	return days(t->tm_year + 1900, t->tm_mon + 1, t->tm_mday) * 86400 + t->tm_hour * 3600 +
	       t->tm_min * 60 + t->tm_sec;
}

time_t time(time_t *out)
{
	struct dosdate_t d;
	struct dostime_t t;
	time_t v;

	_dos_getdate(&d);
	_dos_gettime(&t);
	v = days(d.year, d.month, d.day) * 86400 + t.hour * 3600 + t.minute * 60 + t.second;
	if (out)
		*out = v;
	return v;
}

struct tm *localtime(const time_t *tp)
{
	static struct tm t;
	long day = *tp / 86400, s = *tp % 86400;
	int y = 1970, m = 12;

	while (days(y + 1, 1, 1) <= day)
		y++;
	while (days(y, m, 1) > day)
		m--;
	t = (struct tm){ s % 60, s / 60 % 60, s / 3600, day - days(y, m, 1) + 1, m - 1, y - 1900,
			 (day + 4) % 7, day - days(y, 1, 1), 0 };
	return &t;
}
