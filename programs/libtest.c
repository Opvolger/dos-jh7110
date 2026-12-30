// SPDX-License-Identifier: GPL-2.0-or-later
/* LIBTEST.EXE: tests of the C library in lib/. The results go to the screen */
#include <conio.h>
#include <ctype.h>
#include <direct.h>
#include <dos.h>
#include <errno.h>
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

static int failures;

static void check(int ok, const char *what)
{
	printf("%-4s %s\n", ok ? "ok" : "FAIL", what);
	failures += !ok;
}

static void check_print(const char *want, const char *fmt, ...)
{
	char buf[200];
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (strcmp(buf, want) || n != (int)strlen(want)) {
		printf("FAIL printf %s: \"%s\", want \"%s\"\n", fmt, buf, want);
		failures++;
	}
}

static int by_value(const void *a, const void *b)
{
	int x = *(const int *)a, y = *(const int *)b;

	return (x > y) - (x < y);
}

static jmp_buf env;
static void jump(int n) { longjmp(env, n); }

static void strings(void)
{
	char s[80], *end;

	check_print("-5|   42|42   |00042|+7", "%d|%5d|%-5d|%05d|%+d", -5, 42, 42, 42, 7);
	check_print("ff|FF|0xff|17|4000000000", "%x|%X|%#x|%o|%u", 255, 255, 255, 15, 4000000000u);
	check_print("-9223372036854775807|ffffffffffffffff", "%ld|%lx", -9223372036854775807, -1ul);
	check_print("abc|  abc|abc  |ab|c|%", "%s|%5s|%-5s|%.2s|%c|%%", "abc", "abc", "abc", "abc", 'c');
	check_print("  7|003", "%*d|%.3d", 3, 7, 3);
	check(snprintf(s, 4, "%s", "abcdef") == 6 && !strcmp(s, "abc"), "snprintf cuts off");
	check(sprintf(s, "%s-%d", "x", 12) == 4 && !strcmp(s, "x-12"), "sprintf");
	strcpy(s, "one,two;three");
	check(!strcmp(strtok(s, ",;"), "one") && !strcmp(strtok(NULL, ",;"), "two") &&
	      !strcmp(strtok(NULL, ",;"), "three") && !strtok(NULL, ",;"), "strtok");
	check(!strcmp(strchr("a\\b\\c", '\\'), "\\b\\c") && !strcmp(strrchr("a\\b\\c", '\\'), "\\c"),
	      "strchr, strrchr");
	check(!strcmp(strstr("hello world", "o w"), "o world") && !strstr("abc", "abd"), "strstr");
	check(!stricmp("ReadMe", "README") && strcmp("a", "b") < 0 && !strncmp("abcd", "abce", 3),
	      "string compare");
	strcpy(s, "0123456789");
	memmove(s + 2, s, 5);
	check(!strcmp(s, "0101234789"), "memmove");
	check(strtol(" -0x1fz", &end, 0) == -31 && *end == 'z' && strtoul("777", NULL, 8) == 511 &&
	      atoi("123abc") == 123, "strtol, atoi");
	check(isalpha('x') && !isalpha('1') && isspace('\t') && toupper('q') == 'Q', "ctype");
}

static int equal(double a, double b) { return fabs(a - b) <= 1e-14 * (1 + fabs(b)); }

static void numbers(void)
{
	char s[40], t[40], c;
	int a = 0, b = 0, n = 0;
	unsigned x = 0;
	double d = 0;
	float f = 0;
	short h = 0;
	int ok;

	check(sscanf("  12 -7 0x1F 017", "%d%d%i%i", &a, &b, (int *)&x, &n) == 4 && a == 12 && b == -7 &&
	      x == 31 && n == 15, "sscanf: whole numbers");
	check(sscanf("key_up   72 rest of it\n", "%39s %39[^\n]\n", s, t) == 2 && !strcmp(s, "key_up") &&
	      !strcmp(t, "72 rest of it"), "sscanf: %s and %[^...]");
	check(sscanf("1.5e2,x,65535", "%lf,%c,%hd%n", &d, &c, &h, &n) == 3 && d == 150 && c == 'x' &&
	      h == -1 && n == 13, "sscanf: %lf %c %hd %n");
	check(sscanf("12345", "%2d%f", &a, &f) == 2 && a == 12 && f == 345 && sscanf("", "%d", &a) == EOF &&
	      sscanf("abc", "%d", &a) == 0 && sscanf("10", " 0x%x", &x) == 0 &&
	      sscanf("0x1c", " 0x%x", &x) == 1 && x == 28, "sscanf: width, no match, end");
	check(atof("3.25") == 3.25 && atof("-0.001") == -0.001 && atof("1e10") == 1e10 && atof("x") == 0 &&
	      strtod(".5abc", &(char *){ NULL }) == 0.5, "atof, strtod");
	check(equal(sin(1), 0.8414709848078965) && equal(cos(10), -0.8390715290764524) &&
	      equal(sin(-100), 0.5063656411097588) && equal(tan(0.5), 0.5463024898437905), "sin, cos, tan");
	check(equal(exp(1), 2.718281828459045) && equal(log(10), 2.302585092994046) &&
	      equal(log10(1000), 3) && equal(pow(2, 0.5), 1.4142135623730951) && pow(2, 10) == 1024 &&
	      equal(pow(10, -2.5), 0.0031622776601683794), "exp, log, pow");
	check(equal(atan(1), M_PI / 4) && equal(atan2(1, -1), 3 * M_PI / 4) && equal(atan(-20), -1.5208379310729538) &&
	      sqrt(2) * sqrt(2) - 2 < 1e-15 && floor(-1.5) == -2 && ceil(1.2) == 2 && floor(3) == 3 &&
	      fmod(-7.5, 2) == -1.5, "atan, sqrt, floor, fmod");

	/* memcpy and memset with every alignment */
	static unsigned char from[100], to[100];
	ok = 1;
	for (int i = 0; i < 100; i++)
		from[i] = i + 1;
	for (int i = 0; i < 9; i++)
		for (int j = 0; j < 9; j++)
			for (int len = 0; len < 80; len += 1 + (len > 20) * 6) {
				memset(to, 0xee, 100);
				memcpy(to + i, from + j, len);
				ok &= !memcmp(to + i, from + j, len) && to[i + len] == 0xee && (!i || to[i - 1] == 0xee);
				memcpy(to, from, 100);
				memmove(to + i, to + j, len);
				ok &= !memcmp(to + i, from + j, len) && to[i + len] == from[i + len];
				memset(to + i, 0, len);
				for (int k = 0; k < 100; k++)
					ok &= to[k] == (k >= i && k < i + len ? 0 : from[k]);
			}
	check(ok, "memcpy, memmove, memset");
}

static void memory(void)
{
	static char *p[200];
	int data[] = { 5, -3, 99, 0, 42, -3, 7 }, ok = 1;

	for (int i = 0; i < 200; i++) {
		p[i] = malloc(i * 37 + 1);
		ok &= p[i] != NULL && !((uintptr_t)p[i] & 15);
		if (p[i])
			memset(p[i], i, i * 37 + 1);
	}
	for (int i = 0; i < 200; i += 2)
		free(p[i]);
	for (int i = 1; i < 200; i += 2) {
		p[i] = realloc(p[i], i * 50 + 1);
		for (int n = 0; p[i] && n < i * 37 + 1; n++)
			ok &= p[i][n] == (char)i;
		ok &= p[i] != NULL;
		free(p[i]);
	}
	check(ok, "malloc, realloc, free");
	p[0] = malloc(32 << 20);		/* the smallest board has 64 MB */
	if (p[0])
		p[0][(32 << 20) - 1] = 1;
	check(p[0] != NULL, "malloc 32 MB");
	free(p[0]);
	qsort(data, 7, sizeof(int), by_value);
	for (int i = 1; i < 7; i++)
		ok &= data[i - 1] <= data[i];
	check(ok, "qsort");
	switch (setjmp(env)) {
	case 0:
		jump(3);
		break;
	case 3:
		check(1, "setjmp, longjmp");
		break;
	default:
		check(0, "setjmp, longjmp");
	}
}

static void files(void)
{
	char line[80], *p;
	struct ffblk ff;
	FILE *f = fopen("lib.txt", "w");
	int n;

	check(f && fprintf(f, "line %d\nsecond\n", 1) > 0 && fputs("no end", f) >= 0 && !fclose(f),
	      "write a text file");
	check(!findfirst("LIB.*", &ff, 0) && ff.ff_fsize == 8 + 8 + 6 && !strcmp(ff.ff_name, "LIB.TXT"),
	      "text files have CR LF; findfirst");
	f = fopen("LIB.TXT", "r");
	check(f && fgets(line, 80, f) && !strcmp(line, "line 1\n") && fgets(line, 80, f) &&
	      fgets(line, 80, f) && !strcmp(line, "no end") && !fgets(line, 80, f) && feof(f),
	      "read it with fgets");
	if (f)
		fclose(f);
	f = fopen("LIB.TXT", "ab+");
	n = f ? fwrite("\x1a\n\0x", 1, 4, f) : 0;
	check(n == 4 && !fseek(f, -4, SEEK_END) && ftell(f) == 22 && fgetc(f) == 0x1a &&
	      fgetc(f) == '\n' && fgetc(f) == 0 && ungetc('y', f) == 'y' && fgetc(f) == 'y',
	      "binary file, seek, ungetc");
	if (f)
		fclose(f);
	f = fopen("LIB.BIN", "wb");
	for (n = 0; f && n < 100000; n++)
		fputc(n * 7, f);
	check(f && !fclose(f), "write 100000 bytes with fputc");
	f = fopen("LIB.BIN", "rb");
	for (n = 0; f && fgetc(f) == (n * 7 & 0xff); n++)
		;
	check(n == 100000 && !fclose(f), "read them again");
	/* the same file in parts of all sizes: from the buffer and directly */
	static unsigned char part[5000];
	struct stat st;
	int pos = 0, ok = 1;
	f = fopen("LIB.BIN", "rb+");
	for (int size = 1; f && pos < 100000; size = size * 3 % 4999) {
		n = fread(part, 1, size, f);
		ok &= n == (100000 - pos < size ? 100000 - pos : size);
		for (int i = 0; i < n; i++)
			ok &= part[i] == ((pos + i) * 7 & 0xff);
		pos += n;
		ok &= ftell(f) == pos;
	}
	check(ok && f && pos == 100000, "read them with fread");
	memset(part, 'A', sizeof(part));
	ok = f && !fseek(f, 1000, SEEK_SET) && fputc('B', f) == 'B' && fwrite(part, 1000, 5, f) == 5 &&
	     fwrite("CC", 1, 2, f) == 2 && !fseek(f, 999, SEEK_SET) && fgetc(f) == (999 * 7 & 0xff) &&
	     fgetc(f) == 'B' && fread(part, 1, 5000, f) == 5000 && part[0] == 'A' && part[4999] == 'A' &&
	     fgetc(f) == 'C' && fgetc(f) == 'C' && fgetc(f) == (6003 * 7 & 0xff);
	check(ok && !fclose(f), "fwrite in the middle of a file");
	check(!stat("LIB.BIN", &st) && S_ISREG(st.st_mode) && st.st_size == 100000 && !stat(".", &st) &&
	      S_ISDIR(st.st_mode) && stat("NOFILE.XYZ", &st) < 0, "stat");
	errno = 0;
	check(!fopen("NOFILE.XYZ", "r") && errno == ENOENT, "errno");
	check(!rename("LIB.BIN", "LIB2.BIN") && !remove("LIB2.BIN") && remove("LIB2.BIN") < 0,
	      "rename, remove");
	remove("LIB.TXT");
	p = getenv("COMSPEC");
	check(p && strstr(p, "COMMAND.COM"), "getenv");
	check(getcwd(line, 80) && line[1] == ':' && line[2] == '\\', "getcwd");
}

int main(int argc, char **argv)
{
	time_t t = time(NULL);
	struct tm *tm = localtime(&t);
	struct dosdate_t d;
	int x, y;

	strings();
	numbers();
	memory();
	files();
	_dos_getdate(&d);
	check(tm && tm->tm_year + 1900 == d.year && tm->tm_mon + 1 == d.month && tm->tm_mday == d.day,
	      "time, localtime");
	printf("12345");
	fflush(stdout);
	x = wherex(), y = wherey();
	printf("\r");
	fflush(stdout);
	gotoxy(3, y);
	int moved = wherex() == 3 && wherey() == y;
	gotoxy(1, y);
	check(x == 6 && moved, "screen: wherex, gotoxy");
	check(argc == 1 && strstr(argv[0], "LIBTEST.EXE"), "argv[0]");
	printf("%d failures\n", failures);
	return failures;
}
