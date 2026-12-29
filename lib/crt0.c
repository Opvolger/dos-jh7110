// SPDX-License-Identifier: GPL-2.0-or-later
/* Start of every program. DOS calls _start in U-mode with a0 = PSP, sp = top of the stack. */
#include <dos.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

int main(int argc, char **argv);

uint32_t _psp;
unsigned char _osmajor, _osminor;
char **environ;

#define MAX_ARGS 64
#define MAX_ENV 128

__attribute__((used)) static void start(struct psp *psp)
{
	static char tail[129], *argv[MAX_ARGS + 1], *env[MAX_ENV + 1];
	char *s = (char *)((uintptr_t)psp->env << 4), *d;
	int argc = 1, n = 0;

	_psp = FP_SEG(psp);
	_osmajor = psp->dos_version, _osminor = psp->dos_version >> 8;
	argv[0] = "";
	if (s) {
		for (; *s; s++) {
			if (n < MAX_ENV)
				env[n++] = s;
			while (*s)
				s++;
		}
		s += n ? 1 : 2;		/* an empty environment has two zeros */
		if (s[0] | s[1] << 8)
			argv[0] = s + 2;
	}
	environ = env;

	/* words of the command line; "..." keeps spaces together */
	for (n = 0; n < (psp->tail[0] & 127) && psp->tail[1 + n] != '\r'; n++)
		tail[n] = psp->tail[1 + n];
	for (s = d = tail; argc < MAX_ARGS; ) {
		int quote = 0;
		while (*s == ' ' || *s == '\t')
			s++;
		if (!*s)
			break;
		argv[argc++] = d;
		for (; *s && (quote || (*s != ' ' && *s != '\t')); s++)
			if (*s == '"')
				quote = !quote;
			else
				*d++ = *s;
		if (*s)
			s++;
		*d++ = 0;
	}
	exit(main(argc, argv));
}

asm(".globl _start\n"
    "_start: li ra, 0\n"
    "	li s0, 0\n"
    "	tail start\n");
