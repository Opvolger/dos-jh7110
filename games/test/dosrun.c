// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Test tool, only for Linux: runs a program for RISC-V DOS under qemu-riscv64-static. It loads the
 * real .EXE as the kernel does (exec.c), replaces every "ecall" by "ebreak" and handles the INT in
 * the signal handler of that trap. Only what the games use is there. Differences with DOS that
 * matter for finding errors: memory is filled with garbage, names must be valid 8.3 names.
 *
 *   qemu-riscv64-static dosrun [options] PROGRAM.EXE [arguments]
 *     -d dir      directory that is the current directory of DOS (default: .)
 *     -o dir      where frames.txt, *.raw and sound.pcm (16 bit, stereo) go; without it nothing is written
 *     -f a-b/n    write frames a to b, every n-th, as raw files (768 bytes palette + the pixels)
 *     -k file     key events, lines of "frame code": the code (hex) of INT 16h AH=F0h
 *     -m n        stop after n frames
 *     -r          real time; default is a clock that only moves with frames (1/35 s) and waiting
 *     -z          memory filled with zeros instead of garbage, to compare with host.c
 *     -v          show the DOS calls
 *     -n socket   network (INT 60h) through "passt -f -s socket" or hub.py
 */
#include <stddef.h>
#include <stdint.h>
#include "../../lib/include/dos.h"	/* only for the layout of the PSP */

typedef unsigned long ul;

/* ---- Linux ---- */

static long sys(long nr, long a, long b, long c, long d, long e, long f)
{
	register long a0 asm("a0") = a, a1 asm("a1") = b, a2 asm("a2") = c, a3 asm("a3") = d;
	register long a4 asm("a4") = e, a5 asm("a5") = f, a7 asm("a7") = nr;

	asm volatile("ecall" : "+r"(a0) : "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a5), "r"(a7) : "memory");
	return a0;
}
#define S3(nr, a, b, c) sys(nr, (long)(a), (long)(b), (long)(c), 0, 0, 0)
#define AT_FDCWD (-100)
enum { L_RDONLY = 0, L_WRONLY = 1, L_RDWR = 2, L_CREAT = 0100, L_TRUNC = 01000 };
static long l_open(const char *n, int fl) { return sys(56, AT_FDCWD, (long)n, fl, 0644, 0, 0); }
static long l_close(int fd) { return S3(57, fd, 0, 0); }
static long l_seek(int fd, long p, int w) { return S3(62, fd, p, w); }
static long l_read(int fd, void *b, size_t n) { return S3(63, fd, b, n); }
static long l_write(int fd, const void *b, size_t n) { return S3(64, fd, b, n); }
static _Noreturn void l_exit(int c) { for (;;) S3(94, c, 0, 0); }

void *memcpy(void *d, const void *s, size_t n)
{
	for (char *p = d; n--; )
		*p++ = *(const char *)s, s = (const char *)s + 1;
	return d;
}
void *memset(void *d, int c, size_t n)
{
	for (char *p = d; n--; )
		*p++ = c;
	return d;
}
static size_t len(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
static int upper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
static char *add(char *d, const char *s) { while ((*d = *s++)) d++; return d; }
static char *add_num(char *d, ul v, int base, int width)
{
	char b[24], *p = b + 23;
	*p = 0;
	do *--p = "0123456789abcdef"[v % base], width--; while (v /= base);
	while (width-- > 0) *--p = '0';
	return add(d, p);
}
static void say(const char *s) { l_write(2, s, len(s)); }
static void say_num(const char *s, ul v, int base)
{
	char b[200], *p = add(b, s);
	add(add_num(p, v, base, 0), "\n");
	say(b);
}
static _Noreturn void die(const char *s, const char *t) { say("dosrun: "); say(s); say(t); say("\n"); l_exit(99); }
static ul number(const char **s, int base)
{
	ul v = 0;
	for (;; ++*s) {
		int c = upper(**s), d = c >= '0' && c <= '9' ? c - '0' : c >= 'A' ? c - 'A' + 10 : 99;
		if (d >= base) return v;
		v = v * base + d;
	}
}

/* ---- options and state ---- */

static const char *dir = ".", *out;
static ul first = 1, last = 0, step = 1, max_frames = ~0ul;
static int real_time, verbose, zeros, frames_fd = -1, sound_fd = -1;
static ul vtime = 1000000, frame, asked;		/* microseconds; frames shown */
static uint8_t screen[1280 * 1024] __attribute__((aligned(16))), palette[768];
static int mode = 3, width = 320, lines = 200;
static uint8_t cells[25][80][2];
static int cx, cy;
static struct { ul frame; unsigned code; } keys[4096];
static int key_count, key_next;
static int fds[20];
static uint8_t *mem, *mem_top;
#define MEM_SIZE (1ul << 30)
static ul sound_rate, sound_written, sound_start;
static uint8_t sigstack[65536] __attribute__((aligned(16)));

static ul now(void)
{
	struct { long s, ns; } t;
	if (!real_time) {
		if (++asked > 1000)		/* the program waits for the clock */
			vtime += 100;
		return vtime;
	}
	S3(113, 1, &t, 0);
	return t.s * 1000000 + t.ns / 1000;
}

static void end(int code)
{
	for (int y = 0; y < 25 && cells[0][0][0]; y++) {	/* the text screen, if there was one */
		char b[82];
		for (int x = 0; x < 80; x++)
			b[x] = cells[y][x][0] < 32 || cells[y][x][0] > 126 ? '.' : cells[y][x][0];
		b[80] = '\n', b[81] = 0;
		say(b);
	}
	if (mode != 3)
		say("dosrun: WARNING: the program ended in graphics mode\n");
	say_num("dosrun: frames shown: ", frame, 10);
	say_num("dosrun: exit code ", code & 255, 10);
	l_exit(code & 255);
}

/* DOS gives an error for these, so the file is not found */
static char *bad_name(const char *why, const char *name)
{
	say("dosrun: "), say(why), say(name), say("\n");
	return "/no such directory/x";
}

/* a DOS name to a Linux name; checks that DOS would accept it */
static char *path(const char *name)
{
	static char b[2][512];
	static int which;
	char *d = b[which ^= 1], *start = d;
	const char *s = name;

	if (s[0] && s[1] == ':')
		s += 2;
	d = add(add(d, dir), "/");
	while (*s) {
		int n = 0, ext = -1;
		if (*s == '\\' || *s == '/') {
			*d++ = '/', s++;
			continue;
		}
		if (s[0] == '.' && (!s[1] || s[1] == '\\' || s[1] == '/')) {
			*d++ = '.', s++;
			continue;
		}
		for (; *s && *s != '\\' && *s != '/'; s++) {
			if (*s == '.' && ext >= 0)
				return bad_name("two dots in the name ", name);
			if (*s == '.')
				ext = 0;
			else if (ext >= 0)
				ext++;
			else
				n++;
			if (*(const uint8_t *)s < 33 || *s == '"' || *s == '*' || *s == '?')
				return bad_name("bad character in the name ", name);
			*d++ = upper(*s);
		}
		if (n < 1 || n > 8 || ext > 3)
			return bad_name("not an 8.3 name: ", name);
	}
	*d = 0;
	return start;
}

static void show(void)
{
	char b[600], *p;
	ul h = 14695981039346656037ul, k = h;

	frame++;
	asked = 0;
	vtime += 28572;
	if (frames_fd >= 0) {
		for (int i = 0; i < 768; i++)
			k = (k ^ palette[i]) * 1099511628211ul;
		for (int i = 0; i < width * lines; i++)
			h = (h ^ screen[i]) * 1099511628211ul;
		p = add_num(b, frame, 10, 0);
		p = add_num(add(p, " "), k, 16, 16);
		p = add(add_num(add(p, " "), h, 16, 16), "\n");
		l_write(frames_fd, b, p - b);
	}
	if (out && frame >= first && frame <= last && (frame - first) % step == 0) {
		int fd;
		add(add_num(add(add(b, out), "/f"), frame, 10, 6), ".raw");
		fd = l_open(b, L_WRONLY | L_CREAT | L_TRUNC);
		l_write(fd, palette, 768);
		l_write(fd, screen, width * lines);
		l_close(fd);
	}
	if (frame >= max_frames) {
		say("dosrun: enough frames\n");
		l_exit(0);
	}
}

static void text(int c)
{
	char ch = c;
	if (c == '\r') cx = 0; else if (c == '\n') cy = cy < 24 ? cy + 1 : 24; else if (c >= 32) cx++;
	if (c == '\r') return;
	l_write(1, &ch, 1);
}

/* ---- the calls ---- */

struct sigregs { ul pc, ra, sp, gp, tp, t0, t1, t2, s0, s1, a0, a1, a2, a3, a4, a5, a6, a7, more[14]; };

static int fail(struct sigregs *r, int err) { r->a0 = err; r->a6 |= 1; return 0; }
static int dos_error(long l) { return l == -2 ? 2 : l == -20 ? 3 : l == -17 ? 80 : l == -24 ? 4 : 5; }

static int new_handle(struct sigregs *r, long fd)
{
	if (fd < 0)
		return fail(r, dos_error(fd));
	for (int i = 5; i < 20; i++)
		if (fds[i] < 0) {
			fds[i] = fd;
			r->a0 = i;
			return 1;
		}
	return fail(r, 4);
}

/* does "LIB.*" fit "LIB.TXT"? Only names in capitals exist */
static int fits(const char *p, const char *n)
{
	for (; *p; p++) {
		if (*p == '*') {
			while (*n && *n != '.') n++;
			continue;
		}
		if (upper(*p) != *n) return 0;
		n++;
	}
	return !*n;
}

static uint8_t *dta;
/* first: a new search; else the next name of the last one */
static int find(const char *pattern, int first)
{
	static uint8_t list[65536], *e;
	static long n;
	static char where[256], *names;
	int fd;

	if (first) {
		names = where;
		add(where, pattern);
		for (char *p = where; *p; p++) if (*p == '/' || *p == '\\' || *p == ':') names = p + 1;
		char c = *names;
		*names = 0;
		fd = l_open(path(where), 0200000);	/* O_DIRECTORY */
		*names = c;
		if (fd < 0) return n = 0;
		n = S3(61, fd, list, sizeof(list));
		l_close(fd);
		e = list;
	}
	while (n && e < list + n) {
		const char *name = (char *)e + 19;
		char full[300];

		e += *(uint16_t *)(e + 16);
		if (!fits(names, name) || len(name) > 12) continue;
		add(full, where);
		add(full + (names - where), name);
		fd = l_open(path(full), L_RDONLY);
		struct ffblk *f = (struct ffblk *)dta;
		f->ff_attrib = 0x20, f->ff_fdate = (2026 - 1980) << 9 | 12 << 5 | 29, f->ff_ftime = 12 << 11;
		f->ff_fsize = l_seek(fd, 0, 2);
		add(f->ff_name, name);
		l_close(fd);
		return 1;
	}
	return 0;
}

static void int21(struct sigregs *r)
{
	unsigned ah = r->a0 >> 8 & 0xff, al = r->a0 & 0xff;
	const char *name = (const char *)r->a3;
	int fd = r->a1 < 20 ? fds[r->a1] : -1;
	long n;

	r->a6 = 0;
	if (verbose) {
		say_num("INT 21h ", r->a0, 16);
		if (ah == 0x3d || ah == 0x3c || ah == 0x41 || ah == 0x39 || ah == 0x43) say(name), say("\n");
	}
	switch (ah) {
	case 0x02: text(r->a3 & 0xff); return;
	case 0x07: case 0x08: r->a0 = 0; return;
	case 0x0b: r->a0 = r->a0 & ~0xfful; return;
	case 0x19: r->a0 = 2; return;
	case 0x1a: dta = (uint8_t *)r->a3; return;
	case 0x2f: r->a1 = (ul)dta & 15, r->t1 = (ul)dta >> 4; return;
	case 0x43:
		n = l_open(path(name), L_RDONLY);
		if (n < 0) { fail(r, dos_error(n)); return; }
		l_close(n);
		n = l_open(path(name), 0200000);		/* O_DIRECTORY */
		r->a2 = n < 0 ? 0x20 : 0x10;
		if (n >= 0) l_close(n);
		return;
	case 0x47: *(char *)r->a4 = 0; return;
	case 0x4e: case 0x4f: if (!find(name, ah == 0x4e)) fail(r, 18); return;
	case 0x57: r->a3 = (2026 - 1980) << 9 | 12 << 5 | 29, r->a2 = 12 << 11; return;
	case 0x2a: r->a2 = 2026, r->a3 = 12 << 8 | 29, r->a0 = 2; return;
	case 0x2c: r->a2 = 12 << 8, r->a3 = 0; return;
	case 0x39: n = S3(34, AT_FDCWD, path(name), 0755); if (n < 0) fail(r, dos_error(n)); return;
	case 0x3c: new_handle(r, l_open(path(name), L_RDWR | L_CREAT | L_TRUNC)); return;
	case 0x3d: new_handle(r, l_open(path(name), al & 3)); return;
	case 0x3e: if (fd < 0) { fail(r, 6); return; } l_close(fd); fds[r->a1] = -1; return;
	case 0x3f:
	case 0x40:
		if (fd < 0) { fail(r, 6); return; }
		if (ah == 0x40 && r->a1 <= 2) {
			for (ul i = 0; i < r->a2; i++) text(((uint8_t *)r->a3)[i]);
			r->a0 = r->a2;
			return;
		}
		n = ah == 0x3f ? l_read(fd, (void *)r->a3, r->a2) : l_write(fd, (void *)r->a3, r->a2);
		if (n < 0) fail(r, 5); else r->a0 = n;
		return;
	case 0x41: n = sys(35, AT_FDCWD, (long)path(name), 0, 0, 0, 0); if (n < 0) fail(r, dos_error(n)); return;
	case 0x42:
		if (fd < 0) { fail(r, 6); return; }
		n = l_seek(fd, (int)((r->a2 & 0xffff) << 16 | (r->a3 & 0xffff)), al);
		if (n < 0) { fail(r, 25); return; }
		r->a0 = n & 0xffff, r->a3 = n >> 16 & 0xffff;
		return;
	case 0x44: r->a3 = r->a1 <= 2 ? 0x80d3 : 2; r->a0 = r->a3; return;
	case 0x48: {
		ul size = (r->a1 << 4) + 16;
		if (size > (ul)(mem_top - mem)) { r->a1 = (mem_top - mem - 16) >> 4; fail(r, 8); return; }
		r->a0 = ((ul)mem + 16) >> 4;
		mem += size;
		return;
	}
	case 0x49: return;
	case 0x4c: end(al); return;
	case 0x56: n = sys(276, AT_FDCWD, (long)path(name), AT_FDCWD, (long)path((char *)r->a5), 1, 0);
		if (n < 0) fail(r, dos_error(n));
		return;
	}
	say_num("dosrun: INT 21h function not there: ", r->a0, 16);
	l_exit(98);
}

/* the part of kernel/video.c with 256 colours */
static int vesa(struct sigregs *r, int al)
{
	static uint16_t modes[][3] = {
		{ 0x150, 320, 240 }, { 0x100, 640, 400 }, { 0x101, 640, 480 }, { 0x103, 800, 600 },
		{ 0x105, 1024, 768 }, { 0x151, 1280, 720 }, { 0x107, 1280, 1024 }, { 0xffff, 0, 0 },
	}, list[8];
	uint8_t *p = (uint8_t *)r->a5;
	unsigned nr = (al == 1 ? r->a2 : r->a1) & 0x1ff, i;

	for (i = 0; i < 8; i++)
		list[i] = modes[i][0];
	switch (al) {
	case 0x00:
		memset(p, 0, 512);
		memcpy(p, "VESA\0\2", 6);
		*(uint32_t *)(p + 14) = (ul)list;
		return 1;
	case 0x01:
	case 0x02:
		for (i = 0; list[i] != nr; i++)
			if (list[i] == 0xffff)
				return 0;
		if (al == 0x02) {
			mode = nr, width = modes[i][1], lines = modes[i][2];
			memset(screen, 0, sizeof(screen));
			return 1;
		}
		memset(p, 0, 256);
		*(uint16_t *)p = 0xfb;
		*(uint16_t *)(p + 16) = *(uint16_t *)(p + 18) = modes[i][1];
		*(uint16_t *)(p + 20) = modes[i][2];
		p[25] = 8, p[27] = 4;
		*(ul *)(p + 72) = (ul)screen;
		return 1;
	case 0x08:
		return (r->a1 & 0xffff) == 0x800;
	case 0x09:
		if (r->a1 & 0x7f || r->a2 + r->a3 > 256)
			return 0;
		for (i = 0; i < r->a2; i++)		/* B G R 0 of 8 bits; frames have R G B of 6 bits */
			for (int c = 0; c < 3; c++)
				palette[(r->a3 + i) * 3 + c] = p[4 * i + 2 - c] >> 2;
		return 1;
	}
	return 0;
}

/* the network driver, kernel/jh7110/net.c. passt wants the length of 4 bytes, high byte first, before each frame */
static int net_fd = -1;

static void net_open(const char *name)
{
	struct { uint16_t family; char path[108]; } a = { .family = 1 };

	add(a.path, name);
	net_fd = S3(198, 1, 1, 0);
	if (S3(203, net_fd, &a, sizeof(a)) < 0) die("no connection with ", name);
}

static void int60(struct sigregs *r)
{
	static uint8_t config[64];
	static ul config_size;
	uint8_t h[4];
	ul size = r->a2 & 0xffff;

	r->a6 = 0;
	switch (net_fd < 0 ? 0 : r->a0 >> 8 & 0xff) {
	case 0x01: r->a0 = 0; return;
	case 0x04:
		h[0] = h[1] = 0, h[2] = size >> 8, h[3] = size;
		l_write(net_fd, h, 4);
		l_write(net_fd, (void *)r->a4, size);
		return;
	case 0x06: 		/* another address for every running program */
		size = S3(172, 0, 0, 0);
		memcpy((void *)r->a5, (uint8_t[]){ 2, 0, 0, size >> 16, size >> 8, size }, 6), r->a2 = 6;
		return;
	case 0xf0: r->a0 = 1000, r->a1 = 1; return;
	case 0xf1:
		r->a2 = 0;
		if (sys(207, net_fd, (long)h, 4, 0x40, 0, 0) != 4) return;
		if ((ul)(h[2] << 8 | h[3]) > size) die("network frame too long", "");
		r->a2 = h[2] << 8 | h[3];
		sys(207, net_fd, r->a5, r->a2, 0x100, 0, 0);
		return;
	case 0xf2: return;
	case 0xf3:
		if (r->a0 & 1) memcpy(config, (void *)r->a5, config_size = size);
		else memcpy((void *)r->a5, config, r->a2 = config_size);
		return;
	}
	r->a3 = 11 << 8, r->a6 = 1;
}

static void int10(struct sigregs *r)
{
	unsigned ah = r->a0 >> 8 & 0xff, al = r->a0 & 0xff;

	switch (ah) {
	case 0x00:
		mode = al, width = 320, lines = 200;
		if (al == 0x13) memset(screen, 0, sizeof(screen));
		return;
	case 0x03: r->a3 = cy << 8 | cx; return;
	case 0x02: cx = r->a3 & 0xff, cy = r->a3 >> 8 & 0xff; return;
	case 0x09:
		for (int i = 0; i < (int)r->a2 && cx + i < 80; i++)
			cells[cy][cx + i][0] = al, cells[cy][cx + i][1] = r->a1;
		return;
	case 0x10:
		if (al != 0x12 || (r->a1 & 0xffff) + (r->a2 & 0xffff) > 256) break;
		for (ul i = 0; i < r->a2 * 3; i++) {
			uint8_t v = ((uint8_t *)r->a3)[i];
			if (v > 63) die("palette value above 63", "");
			palette[r->a1 * 3 + i] = v;
		}
		return;
	case 0xf0: r->a0 = (ul)screen; return;
	case 0x4f: r->a0 = vesa(r, al) ? 0x004f : 0x014f; return;
	case 0xf1:
		if (mode == 3) die("frame shown in text mode", "");
		show();
		return;
	}
	say_num("dosrun: INT 10h function not there: ", r->a0, 16);
	l_exit(98);
}

/* docs/video-and-sound.md, section 8 */
static void int66(struct sigregs *r)
{
	ul frame_size = 4, played = sound_rate ? (now() - sound_start) * sound_rate / 1000000 : 0, n, room;

	if (played > sound_written) {		/* silence: the program was late */
		static const uint8_t zero[4096];
		for (ul gap = (played - sound_written) * frame_size; sound_fd >= 0 && gap; gap -= n) {
			n = gap < sizeof(zero) ? gap : sizeof(zero);
			l_write(sound_fd, zero, n);
		}
		if (sound_written) say_num("dosrun: sound was late, frames: ", played - sound_written, 10);
		sound_written = played;
	}
	switch (r->a0 >> 8 & 0xff) {
	case 0: r->a0 = 0x100; return;
	case 1: sound_rate = r->a1; sound_start = now(); sound_written = 0; r->a0 = 0; return;
	case 2:
		n = r->a2, room = sound_rate / 4 - (sound_written - played);
		if (n > room) n = room;
		if (sound_fd >= 0) l_write(sound_fd, (void *)r->a3, n * frame_size);
		sound_written += n;
		r->a0 = n;
		return;
	case 3: r->a0 = sound_written - played; return;
	case 4: return;
	}
}

static void crash(int sig, struct sigregs *r)
{
	say_num("dosrun: CRASH, signal ", sig, 10);
	say_num("  pc  (hex) ", r->pc, 16);
	say_num("  ra  ", r->ra, 16);
	say_num("  a0  ", r->a0, 16);
	say_num("  a1  ", r->a1, 16);
	l_exit(97);
}

static void trap(int sig, void *info, uint8_t *uc)
{
	struct sigregs *r = (struct sigregs *)(uc + 176);
	unsigned ah = r->a0 >> 8 & 0xff;

	(void)info;
	if (sig != 5 || *(uint16_t *)r->pc != 0x0073)	/* low half of "ebreak" */
		crash(sig, r);
	r->pc += 4;
	switch (r->a7) {
	case 0x21: int21(r); return;
	case 0x10: int10(r); return;
	case 0x15:
		if (ah != 0x86) break;
		if (real_time) {
			ul us = (r->a2 & 0xffff) << 16 | (r->a3 & 0xffff);
			long t[2] = { us / 1000000, us % 1000000 * 1000 };
			S3(101, t, 0, 0);
		} else
			vtime += (r->a2 & 0xffff) << 16 | (r->a3 & 0xffff);
		return;
	case 0x16:
		if (ah != 0xf0) break;
		r->a0 = 0;
		if (key_next < key_count && keys[key_next].frame <= frame)
			r->a0 = keys[key_next++].code;
		return;
	case 0x1a:
		if (ah == 0) { ul t = now() * 182 / 10000000; r->a2 = t >> 16; r->a3 = t & 0xffff; r->a0 = 0; return; }
		if (ah != 0xf0) break;
		r->a0 = now();
		return;
	case 0x33: r->a0 = r->a1 = r->a2 = r->a3 = 0; return;	/* no mouse */
	case 0x60: int60(r); return;
	case 0x66: int66(r); return;
	}
	say_num("dosrun: INT not there: ", r->a7, 16);
	say_num("  AX ", r->a0, 16);
	l_exit(98);
}

/* ---- loading, as in freedos/kernel/kernel/riscv/exec.c ---- */

static ul load(const char *name, ul *entry)
{
	struct { uint8_t id[16]; uint16_t type, machine; uint32_t v; ul entry, phoff, shoff; uint32_t fl;
		 uint16_t ehsize, phentsize, phnum, a, b, c; } h;
	struct { uint32_t type, flags; ul off, vaddr, paddr, filesz, memsz, align; } s[16];
	ul base = ((ul)mem + 256 + 0xffff) & ~0xfffful, high = 0, rela = 0, relasz = 0, stack = 0x10000;
	int fd = l_open(name, L_RDONLY), patched = 0;

	if (fd < 0) die("cannot open ", name);
	if (l_read(fd, &h, sizeof(h)) != sizeof(h) || h.machine != 243 || h.type != 3 || h.phnum > 16)
		die("not a program: ", name);
	l_seek(fd, h.phoff, 0);
	l_read(fd, s, h.phnum * sizeof(s[0]));
	for (int i = 0; i < h.phnum; i++) {
		if (s[i].type == 0x6474e551 && s[i].memsz) stack = s[i].memsz;
		if (s[i].type != 1) continue;
		if (s[i].vaddr + s[i].memsz > high) high = s[i].vaddr + s[i].memsz;
	}
	memset((void *)base, 0, high);
	for (int i = 0; i < h.phnum; i++) {
		if (s[i].type != 1) continue;
		l_seek(fd, s[i].off, 0);
		if (l_read(fd, (void *)(base + s[i].vaddr), s[i].filesz) != (long)s[i].filesz) die("cannot read ", name);
		if (s[i].flags & 1)
			for (ul p = base + s[i].vaddr; p + 4 <= base + s[i].vaddr + s[i].filesz; p += 2)
				if (((uint16_t *)p)[0] == 0x0073 && ((uint16_t *)p)[1] == 0)
					((uint16_t *)p)[1] = 0x0010, patched++;
	}
	for (int i = 0; i < h.phnum; i++)
		if (s[i].type == 2)
			for (ul *d = (ul *)(base + s[i].vaddr); d[0]; d += 2) {
				if (d[0] == 7) rela = d[1];
				if (d[0] == 8) relasz = d[1];
			}
	for (ul *q = (ul *)(base + rela); relasz; relasz -= 24, q += 3) {
		if (q[1] != 3 && q[1]) die("strange relocation in ", name);
		if (q[1]) *(ul *)(base + q[0]) = base + q[2];
	}
	l_close(fd);
	asm volatile("fence.i");
	say_num("dosrun: loaded at (hex) ", base, 16);
	say_num("dosrun: ecalls replaced: ", patched, 10);
	*entry = base + h.entry;
	mem = (uint8_t *)((base + high + stack + 4095) & ~4095ul);
	return base;
}

static void read_keys(const char *name)
{
	static char b[65536];
	const char *p = b;
	int fd = l_open(name, L_RDONLY);
	long n = l_read(fd, b, sizeof(b) - 1);

	if (n < 0) die("cannot read ", name);
	while (*p && key_count < 4096) {
		if (*p >= '0' && *p <= '9') {
			keys[key_count].frame = number(&p, 10);
			while (*p == ' ') p++;
			keys[key_count++].code = number(&p, 16);
		}
		while (*p && *p++ != '\n')
			;
	}
}

__attribute__((used)) static _Noreturn void start(long *sp)
{
	int argc = sp[0], i;
	const char **argv = (const char **)(sp + 1);
	uint8_t *psp, *env;
	ul entry, base, top;
	char b[600], *t;
	const char *i0;
	struct { void *handler; ul flags, mask; } sa = { trap, 0x8000004, 0 };	/* SA_ONSTACK, SA_SIGINFO */
	struct { void *sp; int flags; size_t size; } ss = { sigstack, 0, sizeof(sigstack) };

	for (i = 1; i < argc && argv[i][0] == '-'; i++) {
		const char *a = i + 1 < argc ? argv[i + 1] : "";
		switch (argv[i][1]) {
		case 'd': dir = a, i++; break;
		case 'o': out = a, i++; break;
		case 'k': read_keys(a), i++; break;
		case 'm': max_frames = number(&a, 10), i++; break;
		case 'f':
			first = last = number(&a, 10), i++;
			if (*a == '-') a++, last = number(&a, 10);
			if (*a == '/') a++, step = number(&a, 10);
			break;
		case 'r': real_time = 1; break;
		case 'z': zeros = 1; break;
		case 'v': verbose = 1; break;
		case 'n': net_open(a), i++; break;
		default: die("unknown option ", argv[i]);
		}
	}
	if (i >= argc) die("no program", "");
	for (int k = 0; k < 20; k++) fds[k] = k < 3 ? k : -1;
	mem = (uint8_t *)sys(222, 0x50000000, MEM_SIZE, 7, 0x100022, -1, 0);	/* mmap, fixed */
	if ((ul)mem != 0x50000000) die("no memory", "");
	mem_top = mem + MEM_SIZE;
	/* garbage in the part that a program will use: DOS does not clear memory */
	for (ul *p = (ul *)mem; !zeros && p < (ul *)(mem + (64ul << 20)); p++) *p = 0xa5a5a5a5a5a5a5a5ul;
	if (out) {
		add(add(b, out), "/frames.txt");
		frames_fd = l_open(b, L_WRONLY | L_CREAT | L_TRUNC);
		add(add(b, out), "/sound.pcm");
		sound_fd = l_open(b, L_WRONLY | L_CREAT | L_TRUNC);
		if (frames_fd < 0) die("cannot write in ", out);
	}

	/* environment, PSP, image */
	env = mem;
	memcpy(env, "PATH=C:\\\0COMSPEC=C:\\COMMAND.COM\0\0\1\0C:\\", 38);
	for (t = (char *)env + 38, i0 = argv[i]; *i0; i0++)
		if (*i0 == '/') t = (char *)env + 38; else *t++ = *i0;
	*t = 0;
	mem += 4096;
	base = load(argv[i], &entry);
	psp = (uint8_t *)base - 256;
	memset(psp, 0, 256);
	((struct psp *)psp)->env = (ul)env >> 4;
	((struct psp *)psp)->dos_version = 7;
	for (t = b, i++; i < argc; i++) {
		if (len(argv[i]) + (t - b) > 124) die("command line too long", "");
		t = add(add(t, " "), argv[i]);
	}
	*t = 0;
	psp[0x80] = t - b;
	memcpy(psp + 0x81, b, t - b);
	psp[0x81 + (t - b)] = '\r';

	S3(132, &ss, 0, 0);
	static const int sigs[] = { 5, 4, 7, 11, 8 };
	for (unsigned k = 0; k < 5; k++)
		sys(134, sigs[k], (long)&sa, 0, 8, 0, 0);
	top = (ul)mem;
	asm volatile("mv sp, %0; mv a0, %1; jr %2" :: "r"(top), "r"(psp), "r"(entry) : "a0");
	__builtin_unreachable();
}

asm(".globl _start\n_start: .option push\n.option norelax\nlla gp, __global_pointer$\n.option pop\n"
    "mv a0, sp\nandi sp, sp, -16\ntail start\n");
