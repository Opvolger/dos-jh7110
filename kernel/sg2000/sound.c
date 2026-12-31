// SPDX-License-Identifier: GPL-2.0-or-later
/* Sound of the Milk-V Duo S: a USB sound card. dwc2.c asks each millisecond for a packet of 44 or 45 frames */
#include "sg2000.h"
#include "../pcm/pcm.h"

void sound_init(void) { }		/* the card is found by usb_init */
void sound_tick(void) { }
void pcm_wake(void) { usb_sound_start(); }
void pcm_poll(void) { usb_sound_poll(); }
void pcm_forget(void) { }
unsigned pcm_ahead(void) { return 0; }
