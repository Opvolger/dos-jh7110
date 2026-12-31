// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Sound of the SpacemiT K1 over HDMI. A DMA unit goes round in 40 ms of memory on the chip; it cannot read the RAM
 * fast enough. Its interrupt only goes to another processor, so sound_tick fills the memory again, 146 times per second.
 * From Linux 6.6 of SpacemiT (adma-spacemit.c, spacemit-snd-pcm-dma.c); see docs/milkv-jupiter.md.
 */
#include "k1.h"
#include "../pcm/pcm.h"

#define AUDIO_POWER REG(APMU + 0x14c)
#define DMA(r) REG(0xc0883800 + (r))
#define DMA_ON REG(0xc0882050)
#define FIFO 0xc0883980u
#define DESC 0xc08d0000u		/* bytes, source, destination, next */
#define BUFFER 0xc08d0400u

enum { BLOCKS = 4, FRAMES = 1920 /* 15 KB, 10 times the 192 frames of the status bits */, NEAR = 32 /* the DMA reads ahead */ };

static int running, last;		/* last: frame in the buffer that the DMA was at */
static uint64_t last_time;
static uint64_t heard, filled;		/* frames since the start */

/* IEC 60958: 24 bits of sound, valid, status bit, parity; bit 30: the first of 192 frames */
static uint32_t subframe(int16_t v, unsigned frame)
{
	uint32_t w = (uint32_t)(uint16_t)v << 8 | 1 << 24, p;

	frame %= 192;
	if (frame == 25 || frame == 32)		/* 48 kHz, 24 bits */
		w |= 1 << 26;
	p = w ^ w >> 16;
	p ^= p >> 8, p ^= p >> 4, p ^= p >> 2, p ^= p >> 1;
	return w | (p & 1) << 27 | (frame == 0) << 30 | 1u << 31;
}

static void put(uint64_t frame, int16_t left, int16_t right)
{
	unsigned i = frame % FRAMES;

	REG(BUFFER + 8 * i) = subframe(left, i);
	REG(BUFFER + 8 * i + 4) = subframe(right, i);
}

/* where is the DMA? After a long time without us it has gone round more than once: the clock knows */
static void look(void)
{
	uint64_t now = csr_read(time), frames = (now - last_time) * SOUND_RATE / TIMER_HZ;
	int at = (DMA(0x10) - BUFFER) / 8 % FRAMES;
	unsigned n = (at - last + FRAMES) % FRAMES;

	if (frames > n + FRAMES / 2)
		n += (frames - n + FRAMES / 2) / FRAMES * FRAMES;
	heard += n;
	last = at;
	last_time = now;
}

void sound_tick(void)
{
	int16_t part[64][2];

	if (!running)
		return;
	look();
	if (filled < heard + NEAR)		/* too late: a click */
		filled = heard + NEAR;
	while (filled + 64 <= heard + FRAMES - NEAR) {
		pcm_take(part[0], 64);
		for (int i = 0; i < 64; i++)
			put(filled++, part[i][0], part[i][1]);
	}
}

void pcm_wake(void) { }			/* it always runs */
void pcm_poll(void) { sound_tick(); }
unsigned pcm_ahead(void) { return filled - heard; }

void pcm_forget(void)
{
	if (!running)
		return;
	look();
	for (uint64_t f = heard + NEAR; f < filled; f++)
		put(f, 0, 0);
}

/* after display_init */
void sound_init(void)
{
	if (!video_works())
		return;
	REG(0xd4090104) |= 3 << 10;		/* the audio clocks of the PLL */
	AUDIO_POWER |= 1 << 13 | 1 << 12;	/* power, clock */
	delay_us(10);
	AUDIO_POWER |= 1 << 3 | 1 << 2 | 1 << 0;	/* out of reset. The other processor stays off */
	for (int i = 0; !(AUDIO_POWER & 1 << 23); i++) {
		if (i == 100) {			/* the CPU would hang at the first access */
			kprintf("Sound: no power\n");
			return;
		}
		delay_us(100);
	}
	REG(0xc088c038) = (REG(0xc088c038) & ~0x70u) | 1 << 4;	/* bus: 245.76 MHz / 2 */
	REG(0xc088c020) &= ~0x6eu;		/* do not save power, as Linux */
	REG(0xc0882044) = 0x1ff7;		/* 24.576 MHz / 512, on, out of reset */

	DMA(0x40) = 1 << 20;			/* stop */
	delay_us(500);
	DMA_ON = 0;
	for (int i = 0; i < BLOCKS; i++) {
		REG(DESC + 16 * i) = FRAMES / BLOCKS * 8;
		REG(DESC + 16 * i + 4) = BUFFER + i * (FRAMES / BLOCKS * 8);
		REG(DESC + 16 * i + 8) = FIFO;
		REG(DESC + 16 * i + 12) = DESC + 16 * ((i + 1) % BLOCKS);
	}
	for (int i = 0; i < FRAMES; i++)
		put(i, 0, 0);
	REG(0xc0400530) |= 1;			/* HDMI sends sound */
	DMA(0x30) = DESC;
	DMA(0x40) = 5 << 22 | 2 << 4;		/* words of 32 bits, always to the same address */
	DMA_ON = 1;
	DMA(0x20) = FIFO;
	DMA(0x40) |= 1 << 13 | 1 << 12;		/* read the first descriptor, go */
	last_time = csr_read(time);
	running = 1;
	pcm_attach(1);
	kprintf("Sound: HDMI, 48 kHz\n");
}
