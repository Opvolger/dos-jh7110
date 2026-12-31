// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * The part of a sound driver that is the same for a USB sound card (Milk-V Duo S) and HDMI (Milk-V Jupiter): programs
 * write with INT 66h into a ring, the driver takes frames out. SOUND_RATE of board.h, 16 bits, stereo; other rates
 * are converted. Interrupts are off in all of this. ../jh7110/sound.c is older and does the same in the DMA buffer.
 */
#include "pcm.h"

enum { RATE = SOUND_RATE, RING = 16384 /* 0.34 s or more */, AFTER = RATE / 2 /* silence before the stream stops */ };

static int16_t ring[RING][2];
static int present;
static uint64_t played, written;		/* frames since the start: taken by the driver, from the program */
static uint32_t in_step = 1 << 16, in_pos;	/* 16.16: input frames per output frame */
static int in_bits = 16, in_channels = 2;
static int16_t prev[2], next[2];
static uint32_t tone_step, tone_phase, tone_left;
static uint64_t last_use;

static int clip(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

/* the next frames; returns 0 if there was nothing to play for some time */
int pcm_take(int16_t *out, int frames)
{
	if (played < written || tone_left)
		last_use = played;
	for (int i = 0; i < frames; i++, played++) {
		int16_t *f = ring[played % RING];
		int v = 0;

		if (tone_left) {
			v = tone_phase >> 31 ? 6000 : -6000;
			tone_phase += tone_step;
			tone_left--;
		}
		out[2 * i] = clip(f[0] + v), out[2 * i + 1] = clip(f[1] + v);
		f[0] = f[1] = 0;
	}
	return played - last_use < AFTER;
}

void pcm_attach(int on)
{
	present = on;
	sound_stop();
}

void sound_tone(unsigned hz, unsigned ms)
{
	if (!present)
		return;
	tone_step = ((uint64_t)hz << 32) / RATE;
	tone_left = hz ? ms * RATE / 1000 : 0;
	if (tone_left)
		pcm_wake();
}

void sound_stop(void)
{
	tone_left = 0;
	memset(ring, 0, sizeof(ring));
	written = 0;
	in_pos = 0;
	memset(prev, 0, sizeof(prev));
	memset(next, 0, sizeof(next));
	pcm_forget();
}

/* returns the number of frames that fitted */
static unsigned sound_write(const void *data, unsigned frames)
{
	const uint64_t end = played + RING;
	const uint8_t *b = data;
	const int16_t *w = data;
	unsigned n = 0;

	if (written < played)
		written = played;
	for (; written < end; written++) {
		int16_t *f = ring[written % RING];

		while (in_pos >= 1 << 16) {
			if (n == frames)
				goto out;
			for (int c = 0; c < 2; c++) {
				unsigned i = in_channels == 2 ? 2 * n + c : n;

				prev[c] = next[c];
				next[c] = in_bits == 8 ? (b[i] - 128) * 256 : w[i];
			}
			n++;
			in_pos -= 1 << 16;
		}
		for (int c = 0; c < 2; c++)
			f[c] = prev[c] + (int)((next[c] - prev[c]) * (int64_t)in_pos >> 16);
		in_pos += in_step;
	}
out:
	pcm_wake();
	return n;
}

/* The functions are explained in ../jh7110/sound.c */
void int66(struct frame *f)
{
	unsigned bx = f->a1 & 0xffff, cx = f->a2 & 0xffff;
	uint64_t heard;

	switch (f->a0 >> 8 & 0xff) {
	case 0:
		f->a0 = present ? 0x0100 : 0;
		return;
	case 1:
		if (!present || bx < 1000 || ((cx & 0xff) != 8 && (cx & 0xff) != 16) || cx >> 8 < 1 || cx >> 8 > 2)
			break;
		sound_stop();
		in_step = ((uint64_t)bx << 16) / RATE;
		in_bits = cx & 0xff, in_channels = cx >> 8;
		f->a0 = 0, f->a6 = 0;
		return;
	case 2:
		if (!present)
			break;
		f->a0 = sound_write((const void *)f->a3, cx), f->a6 = 0;
		return;
	case 3:
		if (!present)
			break;
		pcm_poll();		/* programs wait in a loop for the end */
		heard = played - pcm_ahead();
		f->a0 = written > heard ? (written - heard) * in_step >> 16 : 0, f->a6 = 0;
		return;
	case 4:
		sound_stop();
		return;
	case 5:
		sound_tone(bx, cx);
		return;
	}
	f->a0 = 0, f->a6 = 1;
}
