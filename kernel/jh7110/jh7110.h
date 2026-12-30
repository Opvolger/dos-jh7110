/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Between the drivers of this board */
#pragma once
#include <stdint.h>

#define SOUND_IRQ 73			/* the DMA controller */
int sound_interrupt(void);		/* these return 0 if there was nothing to do */
void sound_clock(uint32_t khz, int lines);	/* the HDMI signal has changed */
#define USB_IRQ 100
int usb_interrupt(void);
