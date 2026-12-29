// SPDX-License-Identifier: GPL-2.0-or-later
/* LIBTEST.EXE: tests of the C library in lib/. The results go to the screen */
#include <conio.h>
#include <ctype.h>
#include <direct.h>
#include <dos.h>
#include <errno.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
	p[0] = malloc(100 << 20);
	if (p[0])
		p[0][(100 << 20) - 1] = 1;
	check(p[0] != NULL, "malloc 100 MB");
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
