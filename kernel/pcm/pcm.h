/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Between pcm.c and the sound driver of the board; all with interrupts off */
#pragma once
#include "kernel.h"

void pcm_attach(int on);			/* there is a sound device, or not any more */
int pcm_take(int16_t *out, int frames);		/* the next frames; returns 0 if the sound can stop */

/* made by the driver */
void pcm_wake(void);				/* there is something to play */
void pcm_poll(void);				/* called often by programs that wait */
void pcm_forget(void);				/* throw away what was taken but not heard yet */
unsigned pcm_ahead(void);			/* frames that were taken but not heard yet */
