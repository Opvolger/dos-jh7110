// SPDX-License-Identifier: GPL-2.0-or-later
#include <ctype.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct in { FILE *f; const char *s; long n; };	/* n: characters used */

static int get(struct in *in)
{
	int c = in->f ? fgetc(in->f) : *in->s ? (unsigned char)*in->s++ : EOF;

	if (c != EOF)
		in->n++;
	return c;
}

static void unget(struct in *in, int c)
{
	if (c == EOF)
		return;
	in->n--;
	if (in->f)
		ungetc(c, in->f);
	else
		in->s--;
}

static int next_after_space(struct in *in)
{
	int c;

	while (isspace(c = get(in)))
		;
	return c;
}

static void store(void *p, long v, int size)
{
	if (size <= -2)
		*(signed char *)p = v;
	else if (size == -1)
		*(short *)p = v;
	else if (size == 0)
		*(int *)p = v;
	else
		*(long *)p = v;
}

/* collect the text of a number in b; returns its length, 0 if there is no number */
static int number_text(struct in *in, char *b, int max, int width, int *base, int real)
{
	int n = 0, digits = 0, c = next_after_space(in), point = 0, exp = 0;
	int hex = *base == 0 || *base == 16;	/* 0x is allowed */

	if (width <= 0 || width > max - 1)
		width = max - 1;
	for (; c != EOF && n < width; c = get(in)) {
		if ((c == '-' || c == '+') && (n == 0 || (exp && (b[n - 1] | 32) == 'e'))) {
			b[n++] = c;
			continue;
		}
		if (real) {
			if (c == '.' && !point && !exp)
				point = 1;
			else if ((c | 32) == 'e' && digits && !exp)
				exp = 1;
			else if (!isdigit(c))
				break;
			digits += isdigit(c);
		} else if ((c | 32) == 'x' && digits == 1 && b[n - 1] == '0' && n <= 2 && hex) {
			*base = 16;
		} else {
			int v = isdigit(c) ? c - '0' : isalpha(c) ? (c | 32) - 'a' + 10 : 99;
			if (*base == 0 && v < 10)
				*base = c == '0' ? 8 : 10;
			if (v >= (*base ? *base : 10))
				break;
			digits++;
		}
		b[n++] = c;
	}
	unget(in, c);
	b[n] = 0;
	return digits ? n : 0;
}

/* %[...]: fills the table, returns the end of the set */
static const char *char_set(const char *fmt, char *set)
{
	int not = 0, first = 1;

	if (*fmt == '^')
		not = 1, fmt++;
	memset(set, not, 256);
	for (; *fmt && (first || *fmt != ']'); fmt++, first = 0) {
		int from = (unsigned char)*fmt, to = from;
		if (fmt[1] == '-' && fmt[2] && fmt[2] != ']')
			to = (unsigned char)fmt[2], fmt += 2;
		for (; from <= to; from++)
			set[from] = !not;
	}
	return fmt;
}

static int scan(struct in *in, const char *fmt, va_list ap)
{
	int done = 0, c;

	for (; *fmt; fmt++) {
		int skip = 0, width = 0, size = 0, base = 10, n = 0;
		char b[128], set[256], *d;

		if (isspace((unsigned char)*fmt)) {
			unget(in, next_after_space(in));
			continue;
		}
		if (*fmt != '%' || fmt[1] == '%') {
			c = *fmt == '%' ? next_after_space(in) : get(in);
			if (*fmt == '%')
				fmt++;
			if (c != (unsigned char)*fmt) {
				unget(in, c);
				return c == EOF && !done ? EOF : done;
			}
			continue;
		}
		if (*++fmt == '*')
			skip = 1, fmt++;
		while (isdigit((unsigned char)*fmt))
			width = width * 10 + *fmt++ - '0';
		for (;; fmt++)
			if (*fmt == 'l' || *fmt == 'z' || *fmt == 't' || *fmt == 'j')
				size = 1;
			else if (*fmt == 'h')
				size--;
			else
				break;
		if (*fmt == 'n') {
			if (!skip)
				store(va_arg(ap, void *), in->n, size);
			continue;
		}
		/* nothing left at all: EOF, not "no match" */
		c = *fmt == 'c' || *fmt == '[' ? get(in) : next_after_space(in);
		if (c == EOF)
			return done ? done : EOF;
		unget(in, c);

		switch (*fmt) {
		case 'i': base = 0; goto integer;
		case 'o': base = 8; goto integer;
		case 'x': case 'X': case 'p': base = 16; goto integer;
		case 'd': case 'u':
integer:
			if (*fmt == 'p')
				size = 1;
			if (!number_text(in, b, sizeof(b), width, &base, 0))
				return done;
			if (skip)
				continue;
			store(va_arg(ap, void *), *fmt == 'd' || *fmt == 'i' ?
			      strtol(b, NULL, base) : (long)strtoul(b, NULL, base), size);
			break;
		case 'f': case 'e': case 'g': case 'E': case 'G':
			if (!number_text(in, b, sizeof(b), width, &base, 1))
				return done;
			if (skip)
				continue;
			if (size > 0)
				*va_arg(ap, double *) = strtod(b, NULL);
			else
				*va_arg(ap, float *) = strtod(b, NULL);
			break;
		case 'c':
			d = skip ? NULL : va_arg(ap, char *);
			for (width = width ? width : 1; n < width && (c = get(in)) != EOF; n++)
				if (d)
					d[n] = c;
			if (n < width)
				return done;
			break;
		case 's': case '[':
			if (*fmt == '[') {
				fmt = char_set(fmt + 1, set);
				if (!*fmt)
					return done;
			} else {
				for (c = 0; c < 256; c++)
					set[c] = !isspace(c);
			}
			d = skip ? NULL : va_arg(ap, char *);
			for (; (!width || n < width) && (c = get(in)) != EOF; n++) {
				if (!set[c]) {
					unget(in, c);
					break;
				}
				if (d)
					d[n] = c;
			}
			if (!n)
				return done;
			if (d)
				d[n] = 0;
			break;
		default:
			return done;
		}
		done += !skip;
	}
	return done;
}

int vsscanf(const char *s, const char *fmt, va_list ap)
{
	struct in in = { .s = s };

	return scan(&in, fmt, ap);
}

int vfscanf(FILE *f, const char *fmt, va_list ap)
{
	struct in in = { .f = f };

	return scan(&in, fmt, ap);
}

#define SCAN(call) ({ va_list ap; int rc_; va_start(ap, fmt); rc_ = call; va_end(ap); rc_; })
int sscanf(const char *s, const char *fmt, ...) { return SCAN(vsscanf(s, fmt, ap)); }
int fscanf(FILE *f, const char *fmt, ...) { return SCAN(vfscanf(f, fmt, ap)); }
int scanf(const char *fmt, ...) { return SCAN(vfscanf(stdin, fmt, ap)); }
