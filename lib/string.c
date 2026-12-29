// SPDX-License-Identifier: GPL-2.0-or-later
#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>

void *memchr(const void *s, int c, size_t n)
{
	for (const unsigned char *p = s; n--; p++)
		if (*p == (unsigned char)c)
			return (void *)p;
	return NULL;
}

int memicmp(const void *a, const void *b, size_t n)
{
	for (const unsigned char *p = a, *q = b; n--; p++, q++)
		if (tolower(*p) != tolower(*q))
			return tolower(*p) - tolower(*q);
	return 0;
}

size_t strlen(const char *s)
{
	const char *p = s;

	while (*p)
		p++;
	return p - s;
}

size_t strnlen(const char *s, size_t n)
{
	size_t i = 0;

	while (i < n && s[i])
		i++;
	return i;
}

char *stpcpy(char *d, const char *s)
{
	while ((*d = *s++))
		d++;
	return d;
}

char *strcpy(char *d, const char *s)
{
	stpcpy(d, s);
	return d;
}

char *strncpy(char *d, const char *s, size_t n)
{
	size_t i = 0;

	for (; i < n && s[i]; i++)
		d[i] = s[i];
	for (; i < n; i++)
		d[i] = 0;
	return d;
}

char *strcat(char *d, const char *s)
{
	stpcpy(d + strlen(d), s);
	return d;
}

char *strncat(char *d, const char *s, size_t n)
{
	size_t l = strnlen(s, n), e = strlen(d);

	memcpy(d + e, s, l);
	d[e + l] = 0;
	return d;
}

int strncmp(const char *a, const char *b, size_t n)
{
	for (; n--; a++, b++)
		if (*a != *b || !*a)
			return (unsigned char)*a - (unsigned char)*b;
	return 0;
}

int strcmp(const char *a, const char *b) { return strncmp(a, b, -1ul); }

int strncasecmp(const char *a, const char *b, size_t n)
{
	for (; n--; a++, b++) {
		int c = tolower((unsigned char)*a), d = tolower((unsigned char)*b);
		if (c != d || !c)
			return c - d;
	}
	return 0;
}

int strcasecmp(const char *a, const char *b) { return strncasecmp(a, b, -1ul); }

char *strchr(const char *s, int c)
{
	for (;; s++) {
		if (*s == (char)c)
			return (char *)s;
		if (!*s)
			return NULL;
	}
}

char *strrchr(const char *s, int c)
{
	const char *r = NULL;

	for (;; s++) {
		if (*s == (char)c)
			r = s;
		if (!*s)
			return (char *)r;
	}
}

char *strstr(const char *s, const char *what)
{
	size_t n = strlen(what);

	for (;; s++) {
		if (!strncmp(s, what, n))
			return (char *)s;
		if (!*s)
			return NULL;
	}
}

size_t strcspn(const char *s, const char *set)
{
	size_t i = 0;

	while (s[i] && !strchr(set, s[i]))
		i++;
	return i;
}

size_t strspn(const char *s, const char *set)
{
	size_t i = 0;

	while (s[i] && strchr(set, s[i]))
		i++;
	return i;
}

char *strpbrk(const char *s, const char *set)
{
	s += strcspn(s, set);
	return *s ? (char *)s : NULL;
}

char *strtok(char *s, const char *set)
{
	static char *next;

	if (!s)
		s = next;
	if (!s)
		return NULL;
	s += strspn(s, set);
	if (!*s)
		return next = NULL;
	next = s + strcspn(s, set);
	if (*next)
		*next++ = 0;
	else
		next = NULL;
	return s;
}

char *strdup(const char *s)
{
	char *p = malloc(strlen(s) + 1);

	return p ? strcpy(p, s) : NULL;
}

char *strlwr(char *s)
{
	for (char *p = s; *p; p++)
		*p = tolower((unsigned char)*p);
	return s;
}

char *strupr(char *s)
{
	for (char *p = s; *p; p++)
		*p = toupper((unsigned char)*p);
	return s;
}

char *strerror(int err)
{
	switch (err) {
	case 0: return "No error";
	case EINVFNC: return "Invalid function";
	case ENOENT: return "File not found";
	case ENOPATH: return "Path not found";
	case EMFILE: return "Too many open files";
	case EACCES: return "Access denied";
	case EBADF: return "Invalid handle";
	case ENOMEM: return "Not enough memory";
	case 11: return "Not a RISC-V program";
	case ENODEV: return "Invalid drive";
	case 18: return "No more files";
	case EEXIST: return "File exists";
	}
	return "DOS error";
}
