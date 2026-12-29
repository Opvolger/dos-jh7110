// SPDX-License-Identifier: GPL-2.0-or-later
/* TESTPIPE.EXE: shows the first line of the standard input */
#include <stdio.h>

int main(void)
{
	char line[80];

	if (fgets(line, sizeof(line), stdin))
		printf("read from the pipe: %s", line);
	return 0;
}
