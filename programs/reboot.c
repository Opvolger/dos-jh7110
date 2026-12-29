// SPDX-License-Identifier: GPL-2.0-or-later
/* REBOOT.COM: write everything to disk and start the computer again */
#include <dos.h>

int main(void)
{
	struct dosregs r = { 0 };

	dos_call(0x0d00, 0, 0, 0);
	int_call(0x19, &r);
	return 1;
}
