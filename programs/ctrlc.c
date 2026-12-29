// SPDX-License-Identifier: GPL-2.0-or-later
/* CTRLC.EXE: test of Ctrl-C (INT 23h). board-tools/run.py presses the keys */
#include <conio.h>
#include <dos.h>
#include <stdio.h>
#include <stdlib.h>

static volatile int count;

static int handler(void)
{
	/* a handler may use DOS itself */
	dos_call(0x0900, 0, 0, (uint64_t)"handler called\r\n$");
	return ++count >= 2;		/* 1 = end the program */
}

int main(int argc, char **argv)
{
	(void)argv;
	if (argc > 1) {			/* no handler of our own: the first Ctrl-C ends us */
		printf("press Ctrl-C\n");
		fflush(stdout);
		for (;;)
			kbhit();
	}
	setvect(0x23, handler);
	printf("press Ctrl-C, then a\n");
	fflush(stdout);
	/* function 08h: reads a key, and checks for Ctrl-C */
	int c = dos_call(0x0800, 0, 0, 0) & 0xff;
	printf("got %c after %d Ctrl-C\n", c, count);
	fflush(stdout);
	dos_call(0x0800, 0, 0, 0);
	printf("FAIL: still running\n");
	return 1;
}
