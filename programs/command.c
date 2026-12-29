// SPDX-License-Identifier: GPL-2.0-or-later
/* COMMAND.COM: a small shell, until FreeCOM is ported */
#include "util.h"

static char *skip(char *s)
{
	while (*s == ' ')
		s++;
	return s;
}

/* cut off the first word of s; returns the rest */
static char *word(char *s)
{
	while (*s && *s != ' ')
		s++;
	if (*s)
		*s++ = 0;
	return skip(s);
}

static void dir(char *path)
{
	struct dta d;
	char pat[140], *q = pat;
	long rc, files = 0, dirs = 0;
	uint64_t bytes = 0;
	struct regs r;

	/* a directory name, or nothing: list everything in it */
	for (char *s = path; *s && q < pat + 128; )
		*q++ = *s++;
	*q = 0;
	rc = *path ? dos(0x4300, 0, 0, P(path)) : 0;
	if (*path) {
		r = (struct regs){ .ax = 0x4300, .dx = P(path) };
		intdos(&r);
		rc = !(r.flags & 1) && r.cx & 0x10;
	}
	if (!*path || rc || q[-1] == '\\' || q[-1] == ':') {
		if (q > pat && q[-1] != '\\' && q[-1] != ':')
			*q++ = '\\';
		*q++ = '*', *q++ = '.', *q++ = '*', *q = 0;
	}

	dos(0x1a00, 0, 0, P(&d));
	for (rc = dos(0x4e00, 0, 0x16, P(pat)); rc >= 0; rc = dos(0x4f00, 0, 0, 0)) {
		const char *n = DTA_NAME(&d);
		print(n);
		for (size_t i = len(n); i < 14; i++)
			print(" ");
		if (DTA_ATTR(&d) & 0x10)
			print("     <DIR>"), dirs++;
		else
			num(DTA_SIZE(&d), 10), files++, bytes += DTA_SIZE(&d);
		print("  "), num((DTA_DATE(&d) >> 9) + 1980, 0), print("-");
		num2(DTA_DATE(&d) >> 5 & 15), print("-"), num2(DTA_DATE(&d) & 31), print(" ");
		num2(DTA_TIME(&d) >> 11), print(":"), num2(DTA_TIME(&d) >> 5 & 63);
		print("\r\n");
	}
	if (rc != -18 || !(files + dirs)) {
		error(rc);
		return;
	}
	num(files, 5), print(" file(s) "), num(bytes, 0), print(" bytes, ");
	num(dirs, 0), print(" dir(s), ");
	r = (struct regs){ .ax = 0x3600 };
	if (path[0] && path[1] == ':')
		r.dx = (path[0] & 31);
	intdos(&r);
	num((r.ax & 0xffff) * (r.bx & 0xffff) * (r.cx & 0xffff), 0), print(" bytes free\r\n");
}

static void copy(const char *from, const char *to, int show)
{
	static uint8_t buf[0x20000];
	long in = dopen(from, 0), out, n = 0;

	if (in < 0) {
		error(in);
		return;
	}
	out = show ? 1 : dcreat(to);
	if (out < 0) {
		error(out);
	} else {
		while ((n = dread(in, buf, sizeof(buf))) > 0) {
			long w = dwrite(out, buf, n);
			if (w != n) {
				print("Disk full\r\n");
				break;
			}
		}
		if (n < 0)
			error(n);
		if (!show)
			dclose(out);
	}
	dclose(in);
}

static void datetime(void)
{
	struct regs r = { .ax = 0x2a00 };

	intdos(&r);
	num(r.cx & 0xffff, 0), print("-"), num2(r.dx >> 8 & 255), print("-"), num2(r.dx & 255);
	r = (struct regs){ .ax = 0x2c00 };
	intdos(&r);
	print(" "), num2(r.cx >> 8 & 255), print(":"), num2(r.cx & 255), print(":");
	num2(r.dx >> 8 & 255), print("\r\n");
}

/* NAME, NAME.COM or NAME.EXE; in the current directory or in A:\ */
static long external(const char *cmd, const char *args)
{
	static const char *const dirs[] = { "", "A:\\" }, *const exts[] = { "", ".COM", ".EXE" };
	char name[160];
	size_t n;
	long rc;

	for (int d = 0; d < 2; d++)
		for (int e = 0; e < 3; e++) {
			for (n = 0; dirs[d][n]; n++)
				name[n] = dirs[d][n];
			for (size_t i = 0; i <= len(cmd); i++)
				name[n + i] = cmd[i];
			for (size_t i = 0; i <= len(exts[e]); i++)
				name[n + len(cmd) + i] = exts[e][i];
			if (!e && cmd[len(cmd) - 1] != 'M' && cmd[len(cmd) - 1] != 'E' &&
			    cmd[len(cmd) - 1] != 'm' && cmd[len(cmd) - 1] != 'e')
				continue;	/* not a name with an extension */
			rc = run_program(name, args);
			if (rc == -11) {
				print("Not a RISC-V program\r\n");
				return 0;
			}
			if (rc >= 0) {
				if (rc)
					print("Exit code "), num(rc & 255, 0), print("\r\n");
				return 0;
			}
			if (rc != -2 && rc != -3)
				return rc;
		}
	print("Unknown command\r\n");
	return 0;
}

int main(void)
{
	static uint8_t line[2 + 128] = { 127 };
	static char line_args[132];
	char cwd[68];
	int n;
	struct regs r;

	print("\r\nTemporary shell, HELP lists the commands\r\n");
	for (;;) {
		char *cmd = (char *)line + 2, *a, *b;
		long rc = 0, drive = dos(0x1900, 0, 0, 0) & 0xff;

		r = (struct regs){ .ax = 0x4700, .si = P(cwd) };
		intdos(&r);
		cmd[0] = 'A' + drive, cmd[1] = 0;
		print(cmd), print(":\\"), print(r.flags & 1 ? "?" : cwd), print(">");
		dos(0x0a00, 0, 0, P(line));
		print("\r\n");
		cmd[line[1]] = 0;
		cmd = skip(cmd);
		a = word(cmd);
		for (n = 0; a[n]; n++)
			line_args[n + 1] = a[n];
		line_args[0] = n ? ' ' : 0, line_args[n + 1] = 0;
		b = word(a);
		word(b);
		if (!*cmd)
			continue;
		if (cmd[1] == ':' && !cmd[2]) {
			dos(0x0e00, 0, 0, (cmd[0] & 31) - 1);
			if ((dos(0x1900, 0, 0, 0) & 0xff) != (cmd[0] & 31) - 1)
				rc = -15;
		} else if (same(cmd, "DIR")) {
			dir(a);
		} else if (same(cmd, "TYPE")) {
			copy(a, NULL, 1);
		} else if (same(cmd, "COPY")) {
			copy(a, b, 0);
		} else if (same(cmd, "DEL")) {
			rc = dos(0x4100, 0, 0, P(a));
		} else if (same(cmd, "REN")) {
			r = (struct regs){ .ax = 0x5600, .dx = P(a), .di = P(b) };
			intdos(&r);
			rc = r.flags & 1 ? -(long)r.ax : 0;
		} else if (same(cmd, "MD")) {
			rc = dos(0x3900, 0, 0, P(a));
		} else if (same(cmd, "RD")) {
			rc = dos(0x3a00, 0, 0, P(a));
		} else if (same(cmd, "CD")) {
			rc = dos(0x3b00, 0, 0, P(a));
		} else if (same(cmd, "TIME")) {
			datetime();
		} else if (same(cmd, "MEM")) {
			r = (struct regs){ .ax = 0x4800, .bx = 0xffffffff };
			intdos(&r);
			num(r.bx * 16 >> 10, 0), print(" KB free\r\n");
		} else if (same(cmd, "VER")) {
			r = (struct regs){ .ax = 0x3000 };
			intdos(&r);
			print("FreeDOS kernel for RISC-V, DOS version ");
			num(r.ax & 255, 0), print("."), num(r.ax >> 8 & 255, 0), print("\r\n");
		} else if (same(cmd, "HELP")) {
			print("DIR TYPE COPY DEL REN MD RD CD TIME MEM VER EXIT, A:\r\n");
		} else if (same(cmd, "EXIT")) {
			return 0;
		} else {
			rc = external(cmd, line_args);
		}
		if (rc < 0)
			error(rc);
	}
}
