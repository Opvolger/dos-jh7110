// SPDX-License-Identifier: GPL-2.0-or-later
#include <errno.h>
#include <io.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#undef stdin
#undef stdout
#undef stderr

enum { READ = 1, WRITE = 2, TEXT = 4, END = 8, ERR = 16, LINE = 32, NOBUF = 64, OPEN = 128,
       APPEND = 256 };

struct _FILE {
	int fd, flags, unget;		/* unget: character + 1 */
	size_t pos, len;		/* reading: next and end; writing: pos bytes are waiting */
	char *buf;
	struct _FILE *next;
};

static char out_buf[BUFSIZ], in_buf[BUFSIZ];
static struct _FILE std[3] = {
	{ .fd = 0, .flags = READ | TEXT | OPEN, .buf = in_buf, .next = &std[1] },
	{ .fd = 1, .flags = WRITE | TEXT | LINE | OPEN, .buf = out_buf, .next = &std[2] },
	{ .fd = 2, .flags = WRITE | TEXT | NOBUF | OPEN },
};
FILE *stdin = &std[0], *stdout = &std[1], *stderr = &std[2];
static struct _FILE *files = std;

int fflush(FILE *f)
{
	int rc = 0;

	if (!f) {
		for (f = files; f; f = f->next)
			if (f->flags & OPEN)
				rc |= fflush(f);
		return rc;
	}
	if (f->flags & WRITE && !f->len && f->pos) {
		if (f->flags & APPEND)
			lseek(f->fd, 0, SEEK_END);
		if (write(f->fd, f->buf, f->pos) != (long)f->pos)
			f->flags |= ERR, rc = EOF;
		f->pos = 0;
	}
	return rc;
}

void _stdio_exit(void) { fflush(NULL); }

/* throw away what was read ahead, so that the file position is right */
static void drop_input(FILE *f)
{
	if (f->len) {
		lseek(f->fd, (long)f->pos - (long)f->len, SEEK_CUR);
		f->pos = f->len = 0;
	}
	f->unget = 0;
}

FILE *fdopen(int fd, const char *mode)
{
	struct _FILE *f;

	for (f = files; f && f->flags & OPEN; f = f->next)
		;
	if (!f) {
		f = calloc(1, sizeof(*f));
		if (!f)
			return NULL;
		f->next = files->next;
		files->next = f;
	}
	f->buf = malloc(BUFSIZ);
	if (!f->buf)
		return NULL;
	f->fd = fd;
	f->pos = f->len = 0;
	f->unget = 0;
	f->flags = OPEN | (*mode == 'r' ? READ : WRITE) | (*mode == 'a' ? APPEND : 0);
	if (strchr(mode, '+'))
		f->flags |= READ | WRITE;
	if (!strchr(mode, 'b'))
		f->flags |= TEXT;
	if (isatty(fd))
		f->flags |= LINE;
	return f;
}

FILE *fopen(const char *name, const char *mode)
{
	int plus = strchr(mode, '+') != NULL, fd;
	FILE *f;

	fd = open(name, *mode == 'r' ? (plus ? O_RDWR : O_RDONLY) :
		  *mode == 'w' ? O_RDWR | O_CREAT | O_TRUNC : O_RDWR | O_CREAT | O_APPEND);
	if (fd < 0)
		return NULL;
	f = fdopen(fd, mode);
	if (!f)
		close(fd);
	return f;
}

int fclose(FILE *f)
{
	int rc = fflush(f);

	if (close(f->fd) < 0)
		rc = EOF;
	if (f->buf && f->buf != in_buf && f->buf != out_buf)
		free(f->buf);
	f->buf = NULL;
	f->flags = 0;
	return rc;
}

static int get_raw(FILE *f)
{
	if (f->pos >= f->len) {
		long n;
		if (f->flags & WRITE)
			fflush(f);
		if (f->flags & LINE || f == stdin)
			fflush(stdout);
		n = read(f->fd, f->buf, BUFSIZ);
		f->pos = f->len = 0;
		if (n <= 0) {
			f->flags |= n ? ERR : END;
			return EOF;
		}
		f->len = n;
	}
	return (unsigned char)f->buf[f->pos++];
}

int fgetc(FILE *f)
{
	int c;

	if (f->unget) {
		c = f->unget - 1;
		f->unget = 0;
		return c;
	}
	if (!(f->flags & READ))
		return EOF;
	c = get_raw(f);
	if (f->flags & TEXT) {
		if (c == '\r') {
			c = get_raw(f);
			if (c != '\n') {
				if (c != EOF)
					f->pos--;
				return '\r';
			}
		} else if (c == 0x1a) {		/* Ctrl-Z ends a text file */
			f->pos--;
			f->flags |= END;
			return EOF;
		}
	}
	return c;
}

int ungetc(int c, FILE *f)
{
	if (c == EOF)
		return EOF;
	f->unget = (c & 0xff) + 1;
	f->flags &= ~END;
	return c;
}

static int put_raw(int c, FILE *f)
{
	if (!f->buf || f->flags & NOBUF) {
		char ch = c;
		if (write(f->fd, &ch, 1) != 1) {
			f->flags |= ERR;
			return EOF;
		}
		return 0;
	}
	f->buf[f->pos++] = c;
	return f->pos == BUFSIZ ? fflush(f) : 0;
}

int fputc(int c, FILE *f)
{
	if (!(f->flags & WRITE))
		return EOF;
	if (f->len || f->unget)
		drop_input(f);
	if (c == '\n' && f->flags & TEXT && put_raw('\r', f))
		return EOF;
	if (put_raw(c, f))
		return EOF;
	if (c == '\n' && f->flags & LINE && fflush(f))
		return EOF;
	return c & 0xff;
}

size_t fread(void *p, size_t size, size_t n, FILE *f)
{
	unsigned char *d = p;
	size_t total = size * n, i = 0;
	int c;

	if (!size)
		return 0;
	while (i < total) {
		/* a binary file: copy from the buffer, or read a large part directly */
		if (!(f->flags & TEXT) && f->flags & READ && !f->unget) {
			size_t part = f->len - f->pos;
			if (f->len && part) {
				part = min(part, total - i);
				memcpy(d + i, f->buf + f->pos, part);
				f->pos += part, i += part;
				continue;
			}
			if (total - i >= BUFSIZ) {
				long got;
				if (f->flags & WRITE)
					fflush(f);
				f->pos = f->len = 0;
				got = read(f->fd, d + i, total - i);
				if (got <= 0) {
					f->flags |= got ? ERR : END;
					break;
				}
				i += got;
				continue;
			}
		}
		c = fgetc(f);
		if (c == EOF)
			break;
		d[i++] = c;
	}
	return i / size;
}

size_t fwrite(const void *p, size_t size, size_t n, FILE *f)
{
	const unsigned char *s = p;
	size_t total = size * n, i = 0;

	if (!size)
		return 0;
	/* binary: a large part goes to DOS directly */
	if (total >= BUFSIZ && !(f->flags & (TEXT | LINE | APPEND)) && f->flags & WRITE) {
		long done;
		if (f->len || f->unget)
			drop_input(f);
		if (fflush(f))
			return 0;
		done = write(f->fd, s, total);
		if (done != (long)total)
			f->flags |= ERR;
		return done < 0 ? 0 : done / size;
	}
	for (; i < total && fputc(s[i], f) != EOF; i++)
		;
	return i / size;
}

char *fgets(char *s, int n, FILE *f)
{
	int i = 0, c = 0;

	while (i < n - 1 && c != '\n' && (c = fgetc(f)) != EOF)
		s[i++] = c;
	if (!i)
		return NULL;
	s[i] = 0;
	return s;
}

int fputs(const char *s, FILE *f)
{
	while (*s)
		if (fputc(*s++, f) == EOF)
			return EOF;
	return 0;
}

long ftell(FILE *f)
{
	long pos = lseek(f->fd, 0, SEEK_CUR);

	if (pos < 0)
		return -1;
	return f->len ? pos - (long)(f->len - f->pos) - !!f->unget : pos + (long)f->pos;
}

int fseek(FILE *f, long pos, int whence)
{
	if (whence == SEEK_CUR) {
		pos += ftell(f);
		whence = SEEK_SET;
	}
	if (fflush(f))
		return -1;
	f->pos = f->len = 0;
	f->unget = 0;
	f->flags &= ~END;
	return lseek(f->fd, pos, whence) < 0 ? -1 : 0;
}

void rewind(FILE *f) { fseek(f, 0, SEEK_SET), clearerr(f); }
int feof(FILE *f) { return !!(f->flags & END); }
int ferror(FILE *f) { return !!(f->flags & ERR); }
void clearerr(FILE *f) { f->flags &= ~(END | ERR); }
int fileno(FILE *f) { return f->fd; }

int setvbuf(FILE *f, char *buf, int mode, size_t size)
{
	(void)buf, (void)size;
	fflush(f);
	f->flags &= ~(LINE | NOBUF);
	f->flags |= mode == _IONBF ? NOBUF : mode == _IOLBF ? LINE : 0;
	return 0;
}

int getchar(void) { return fgetc(stdin); }
int putchar(int c) { return fputc(c, stdout); }
int puts(const char *s) { return fputs(s, stdout) == EOF ? EOF : putchar('\n'); }
void perror(const char *s) { fprintf(stderr, "%s: %s\n", s, strerror(errno)); }

/* ---- printf ---- */

struct out { FILE *f; char *s; size_t n, size; };

static void put(struct out *o, char c)
{
	if (o->f)
		fputc(c, o->f);
	else if (o->n + 1 < o->size)
		o->s[o->n] = c;
	o->n++;
}

static void pad(struct out *o, int c, int n)
{
	while (n-- > 0)
		put(o, c);
}

enum { LEFT = 1, ZERO = 2, PLUS = 4, SPACE = 8, ALT = 16 };

/* sign or prefix, zeros, digits */
static void field(struct out *o, const char *pre, const char *s, int len, int zeros, int width,
		  int flags)
{
	int n = strlen(pre) + zeros + len;

	if (flags & ZERO && !(flags & LEFT) && width > n)
		zeros += width - n, n = width;
	if (!(flags & LEFT))
		pad(o, ' ', width - n);
	while (*pre)
		put(o, *pre++);
	pad(o, '0', zeros);
	while (len--)
		put(o, *s++);
	if (flags & LEFT)
		pad(o, ' ', width - n);
}

/* %f and %e, up to 17 decimals; %g is printed as %f or %e without zeros at the end */
static int real(char *b, double v, int prec, int conv, int alt)
{
	char *p = b;
	int e = 0, g = (conv | 32) == 'g', sci = (conv | 32) == 'e';
	unsigned long ip, fp, scale = 1;

	if (v != v || v > 1.7976931348623157e308) {
		strcpy(b, v != v ? "nan" : "inf");
		return 3;
	}
	if (prec > 17)
		prec = 17;
	if (v) {
		double t = v;
		while (t >= 10)
			t /= 10, e++;
		while (t < 1)
			t *= 10, e--;
		if (g) {
			prec = prec ? prec - 1 : 0;
			sci = e < -4 || e > prec;
			if (!sci)
				prec -= e;
			if (prec > 17)
				prec = 17;
		}
		if (sci || e > 18)
			v = t, sci = 1;
	} else if (g) {
		prec = 0;
	}
	for (int i = 0; i < prec; i++)
		scale *= 10;
	ip = v;
	fp = (v - ip) * scale + 0.5;
	if (fp >= scale) {
		fp -= scale, ip++;
		if (sci && ip == 10)
			ip = 1, e++;
	}
	ultoa(ip, p, 10);
	p += strlen(p);
	if (prec || alt) {
		*p++ = '.';
		for (int i = prec; i--; fp /= 10)
			p[i] = '0' + fp % 10;
		p += prec;
		if (g && !alt) {
			while (p[-1] == '0')
				p--;
			if (p[-1] == '.')
				p--;
		}
	}
	if (sci) {
		*p++ = conv & 32 ? 'e' : 'E';
		*p++ = e < 0 ? '-' : '+';
		e = abs(e);
		if (e < 10)
			*p++ = '0';
		ultoa(e, p, 10);
		p += strlen(p);
	}
	return p - b;
}

static const char flag_chars[] = "-0+ #";	/* in the order of the enum */

static int format(struct out *o, const char *fmt, va_list ap)
{
	for (; *fmt; fmt++) {
		int flags = 0, width = 0, prec = -1, size = 0, len;
		char b[72], sign[3] = "";
		unsigned long v;
		const char *s;

		if (*fmt != '%') {
			put(o, *fmt);
			continue;
		}
		for (fmt++; (s = strchr(flag_chars, *fmt)) && *s; fmt++)
			flags |= 1 << (s - flag_chars);
		if (*fmt == '*') {
			width = va_arg(ap, int), fmt++;
			if (width < 0)
				flags |= LEFT, width = -width;
		}
		while (*fmt >= '0' && *fmt <= '9')
			width = width * 10 + *fmt++ - '0';
		if (*fmt == '.') {
			prec = 0;
			if (*++fmt == '*')
				prec = va_arg(ap, int), fmt++;
			while (*fmt >= '0' && *fmt <= '9')
				prec = prec * 10 + *fmt++ - '0';
		}
		for (;; fmt++)
			if (*fmt == 'l' || *fmt == 'z' || *fmt == 't' || *fmt == 'j')
				size = 2;
			else if (*fmt == 'h')
				size--;
			else
				break;
		switch (*fmt) {
		case 0:
			return o->n;
		case 'c':
			b[0] = va_arg(ap, int);
			field(o, "", b, 1, 0, width, flags & LEFT);
			break;
		case 's':
			s = va_arg(ap, const char *);
			if (!s)
				s = "(null)";
			len = prec < 0 ? strlen(s) : strnlen(s, prec);
			field(o, "", s, len, 0, width, flags & LEFT);
			break;
		case 'd': case 'i': {
			long d = size > 0 ? va_arg(ap, long) : va_arg(ap, int);
			if (size == -1)
				d = (short)d;
			else if (size < -1)
				d = (signed char)d;
			strcpy(sign, d < 0 ? "-" : flags & PLUS ? "+" : flags & SPACE ? " " : "");
			v = d < 0 ? -(unsigned long)d : (unsigned long)d;
			ultoa(v, b, 10);
			goto integer;
		}
		case 'p':
			size = 2, flags |= ALT;
			/* fall through */
		case 'u': case 'x': case 'X': case 'o':
			v = size > 0 ? va_arg(ap, unsigned long) : va_arg(ap, unsigned);
			if (size == -1)
				v = (unsigned short)v;
			else if (size < -1)
				v = (unsigned char)v;
			ultoa(v, b, *fmt == 'u' ? 10 : *fmt == 'o' ? 8 : 16);
			if (flags & ALT && v && *fmt != 'u')
				strcpy(sign, *fmt == 'o' ? "0" : *fmt == 'X' ? "0X" : "0x");
			if (*fmt == 'X')
				strupr(b);
integer:
			len = !v && !prec ? 0 : strlen(b);
			if (prec >= 0)
				flags &= ~ZERO;
			field(o, sign, b, len, prec > len ? prec - len : 0, width, flags);
			break;
		case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': {
			double d = va_arg(ap, double);
			strcpy(sign, __builtin_signbit(d) ? "-" : flags & PLUS ? "+" :
			       flags & SPACE ? " " : "");
			len = real(b, __builtin_fabs(d), prec < 0 ? 6 : prec, *fmt, flags & ALT);
			field(o, sign, b, len, 0, width, flags);
			break;
		}
		default:
			put(o, *fmt);
		}
	}
	return o->n;
}

int vfprintf(FILE *f, const char *fmt, va_list ap)
{
	struct out o = { .f = f };

	return format(&o, fmt, ap);
}

int vsnprintf(char *s, size_t n, const char *fmt, va_list ap)
{
	struct out o = { .s = s, .size = n };
	int rc = format(&o, fmt, ap);

	if (n)
		s[o.n < n ? o.n : n - 1] = 0;
	return rc;
}

int vsprintf(char *s, const char *fmt, va_list ap) { return vsnprintf(s, 0x7fffffff, fmt, ap); }
int vprintf(const char *fmt, va_list ap) { return vfprintf(stdout, fmt, ap); }

#define FORMAT(call) ({ va_list ap; int rc_; va_start(ap, fmt); rc_ = call; va_end(ap); rc_; })
int printf(const char *fmt, ...) { return FORMAT(vfprintf(stdout, fmt, ap)); }
int fprintf(FILE *f, const char *fmt, ...) { return FORMAT(vfprintf(f, fmt, ap)); }
int sprintf(char *s, const char *fmt, ...) { return FORMAT(vsprintf(s, fmt, ap)); }
int snprintf(char *s, size_t n, const char *fmt, ...) { return FORMAT(vsnprintf(s, n, fmt, ap)); }
