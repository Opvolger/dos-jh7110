// SPDX-License-Identifier: GPL-2.0-or-later
/* No sound: INT 66h AH=00h says so, the other functions fail */
#include "kernel.h"

void sound_init(void) { }
void sound_tick(void) { }
void sound_tone(unsigned hz, unsigned ms) { (void)hz, (void)ms; }
void sound_stop(void) { }

void int66(struct frame *f)
{
	unsigned ah = f->a0 >> 8 & 0xff;

	f->a0 = 0;
	f->a6 = ah != 0;
}
