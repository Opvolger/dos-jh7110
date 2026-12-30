// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Sound over HDMI: I2S transmitter 0, fed by a ring of DMA blocks that always runs; without sound
 * it plays silence. 48 kHz, 16 bits, stereo; other rates are converted. Programs use INT 66h.
 * The registers are explained in docs/video-and-sound.md.
 */
#include "kernel.h"
#include "jh7110.h"

#define SYSCRG	((volatile uint32_t *)0x13020000)
#define STGCRG	((volatile uint32_t *)0x10230000)
#define PINS	((volatile uint32_t *)0x13040000)
#define I2S	((volatile uint32_t *)0x120b0000)
#define DMA	((volatile uint32_t *)0x16050000)
#define CH	(DMA + 0x100 / 4)			/* channel 0 */
#define I2S_FIFO 0x120b01c8u

#define ON	(1u << 31)

enum { RATE = 48000, FRAMES = 960 /* 20 ms */, BLOCKS = 16, RING = FRAMES * BLOCKS };

struct descriptor {
	uint64_t src, dst;
	uint32_t count, count_hi;
	uint64_t next;
	uint32_t ctl, ctl_hi, status[6];
};
_Static_assert(sizeof(struct descriptor) == 64, "DMA descriptor");
#define CTL_HI (ON | 1u << 26 | 0xf87c0)		/* valid, interrupt when done, bursts of 16 */

static int16_t ring[RING][2] __attribute__((aligned(4096)));
static volatile struct descriptor desc[BLOCKS] __attribute__((aligned(64)));
static int running;
static uint64_t done;			/* blocks played */
static uint64_t written;		/* frames written by the program, counted from the start */
static uint32_t in_step = 1 << 16, in_pos;	/* 16.16: input frames per output frame */
static int in_bits = 16, in_channels = 2;
static int16_t prev[2], next[2];
static uint32_t tone_step, tone_phase, tone_left;
static uint64_t tone_at;

static int wait_bits(volatile uint32_t *reg, uint32_t bits)
{
	for (uint64_t t = csr_read(time); csr_read(time) - t < 400000;)
		if ((*reg & bits) == bits)
			return 0;
	return -1;
}

static void dma_start(unsigned block)
{
	CH[0x20 / 4] = 47 << 11 | 15;		/* linked lists, request line 47 */
	CH[0x24 / 4] = 1;			/* memory to device */
	CH[0x28 / 4] = (uint64_t)&desc[block];
	CH[0x2c / 4] = 0;
	CH[0x98 / 4] = ~0u;
	CH[0x80 / 4] = 0x7fe3;			/* note errors too */
	CH[0x90 / 4] = 1;			/* interrupt: a block is done */
	asm volatile("fence iorw, iorw");
	DMA[0x18 / 4] = 0x101;
}

/* frames played since the start */
static uint64_t played(void)
{
	uint32_t offset = (CH[0] - (uint32_t)(uint64_t)ring) / 4;

	return offset < RING ? done * FRAMES + (offset + RING - done % BLOCKS * FRAMES) % RING : done * FRAMES;
}

static int clip(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }

/* the beep is added to what is there, up to 3 blocks ahead */
static void add_tone(void)
{
	uint64_t end = (done + 3) * FRAMES;

	if (tone_at < (done + 1) * FRAMES)
		tone_at = (done + 1) * FRAMES;
	for (; tone_left && tone_at < end; tone_left--, tone_at++) {
		int16_t *f = ring[tone_at % RING];
		int v = tone_phase >> 31 ? 6000 : -6000;

		tone_phase += tone_step;
		f[0] = clip(f[0] + v), f[1] = clip(f[1] + v);
	}
}

/* give the blocks that were played back to the DMA, with silence in them */
static int service(void)
{
	unsigned now = (CH[0] - (uint32_t)(uint64_t)ring) / 4 / FRAMES;
	int n = 0;

	if (!(DMA[0x18 / 4] & 1)) {		/* it stopped at a block that we did not give back in time */
		for (int i = 0; i < BLOCKS; i++)
			desc[i].ctl_hi = CTL_HI;
		memset(ring, 0, sizeof(ring));
		done = (done / BLOCKS + 1) * BLOCKS;
		dma_start(0);
		return 1;
	}
	for (; now < BLOCKS && done % BLOCKS != now && n < BLOCKS; n++) {
		memset(ring[done % BLOCKS * FRAMES], 0, FRAMES * 4);
		asm volatile("fence rw, rw");
		desc[done % BLOCKS].ctl_hi = CTL_HI;
		done++;
	}
	add_tone();
	return n;
}

int sound_interrupt(void)
{
	uint32_t why = CH[0x88 / 4];

	CH[0x98 / 4] = why;
	return service() || why;
}

void sound_tick(void)
{
	if (running)
		service();
}

/* khz, lines: the pixel clock and the height of the HDMI signal */
static void hdmi_sound(uint32_t khz, int lines)
{
	/* byte 5: 4:3 or 16:9; byte 7: the number of the mode, 0 = a computer mode; byte 3 makes the sum 0 */
	uint8_t avi[17] = { 0x82, 0x02, 0x0d, 0, 0x10, lines == 720 ? 0x28 : 0x18, 0, lines == 480 ? 1 : lines == 720 ? 4 : 0 };
	static const uint8_t audio[] = { 0x84, 0x01, 0x0a, 0x70, 0x01, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	volatile uint32_t *hdmi = (volatile uint32_t *)0x29590000;

	for (int i = 0; i < 8; i++)
		if (i != 3)
			avi[3] -= avi[i];
	hdmi[0x05] = 2;				/* no sound while we change it */
	hdmi[0x35] = 0x81;			/* from I2S, our own CTS */
	hdmi[0x37] = 2;				/* 48 kHz */
	hdmi[0x38] = 4;
	hdmi[0x39] = 0;
	hdmi[0x3f] = 0, hdmi[0x40] = 0x18, hdmi[0x41] = 0;	/* N = 6144 */
	hdmi[0x45] = khz >> 16, hdmi[0x46] = khz >> 8 & 0xff, hdmi[0x47] = khz & 0xff;	/* CTS */
	hdmi[0x52] = 2;				/* HDMI instead of DVI */
	hdmi[0x9f] = 6;
	for (unsigned i = 0; i < sizeof(avi); i++)
		hdmi[0xa0 + i] = avi[i];
	hdmi[0x9f] = 8;
	for (unsigned i = 0; i < sizeof(audio); i++)
		hdmi[0xa0 + i] = audio[i];
	hdmi[0x05] = 0;
}

/* the HDMI signal has changed */
void sound_clock(uint32_t khz, int lines)
{
	if (running)
		hdmi_sound(khz, lines);
}

/* after video_init */
void sound_init(void)
{
	if (!video_works())
		return;
	/* the 12.288 MHz clock chip is on GPIO4 */
	PINS[0x04 / 4] = (PINS[0x04 / 4] & ~0xffu) | 1;
	PINS[0x9c / 4] = (PINS[0x9c / 4] & ~0xff0000u) | 6 << 16;
	PINS[0x130 / 4] |= 1;
	SYSCRG[0x284 / 4] |= ON;
	SYSCRG[0x48 / 4] &= ~(0x3fu << 24);
	SYSCRG[0x288 / 4] |= ON;
	SYSCRG[0x304 / 4] &= ~(3u << 5);
	if (wait_bits(&SYSCRG[0x314 / 4], 3u << 5)) {
		kprintf("Sound: I2S does not start\n");
		return;
	}
	SYSCRG[0x48 / 4] = (SYSCRG[0x48 / 4] & ~(0x3fu << 24)) | 1u << 24;
	SYSCRG[0x288 / 4] = ON | 4;		/* 12.288 MHz / 4 = 64 * 48 kHz */

	for (int c = 0; c < 4; c++)		/* all off: the DMA data goes to each channel in turn */
		I2S[(0x2c + 0x40 * c) / 4] = 0;
	I2S[0x34 / 4] = 2;			/* 16 bits */
	I2S[0x4c / 4] = 7;
	I2S[0x2c / 4] = 1;
	I2S[0x10 / 4] = 0;
	I2S[0x18 / 4] = 1;
	I2S[0x00 / 4] = 1;
	I2S[0x08 / 4] = 1;
	I2S[0x3c / 4] &= ~0x30u;		/* "FIFO needs data"; the DMA requests need this too */

	STGCRG[0x6c / 4] |= ON;
	STGCRG[0x70 / 4] |= ON;
	STGCRG[0x74 / 4] &= ~(3u << 5);
	if (wait_bits(&STGCRG[0x78 / 4], 3u << 5)) {
		kprintf("Sound: DMA does not start\n");
		return;
	}
	for (int i = 0; i < BLOCKS; i++) {
		desc[i].src = (uint64_t)ring[i * FRAMES];
		desc[i].dst = I2S_FIFO;
		desc[i].count = FRAMES - 1;
		desc[i].next = (uint64_t)&desc[(i + 1) % BLOCKS];
		desc[i].ctl = 0x44a40;		/* 32 bits from memory, 16 bits to the device */
		desc[i].ctl_hi = CTL_HI;
	}
	DMA[0x10 / 4] = 3;
	dma_start(0);
	I2S[0x0c / 4] = 1;			/* clock on */
	hdmi_sound(25200, 480);
	running = 1;
	irq_enable(SOUND_IRQ);
	kprintf("Sound: HDMI, 48 kHz\n");
}

void sound_tone(unsigned hz, unsigned ms)
{
	if (!running)
		return;
	tone_step = hz * 89478ull;		/* 2^32 / 48000 */
	tone_left = hz ? ms * (RATE / 1000) : 0;
	add_tone();
}

void sound_stop(void)
{
	tone_left = 0;
	if (!running)
		return;
	service();
	for (uint64_t f = played() + 64; f < (done + BLOCKS) * FRAMES; f++)
		ring[f % RING][0] = ring[f % RING][1] = 0;
	written = 0;
	in_pos = 0;
	memset(prev, 0, sizeof(prev));
	memset(next, 0, sizeof(next));
}

/* returns the number of frames that fitted */
static unsigned sound_write(const void *data, unsigned frames)
{
	uint64_t now, end;
	const uint8_t *b = data;
	const int16_t *w = data;
	unsigned n = 0;

	service();
	now = played() + 96;			/* what the DMA has already read */
	end = (done + BLOCKS - 1) * FRAMES;
	if (written < now)
		written = now;
	for (; written < end; written++) {
		int16_t *f = ring[written % RING];

		while (in_pos >= 1 << 16) {
			if (n == frames)
				return n;
			for (int c = 0; c < 2; c++) {
				unsigned i = in_channels == 2 ? 2 * n + c : n;

				prev[c] = next[c];
				next[c] = in_bits == 8 ? (b[i] - 128) * 256 : w[i];
			}
			n++;
			in_pos -= 1 << 16;
		}
		for (int c = 0; c < 2; c++)
			f[c] = clip(f[c] + prev[c] + (int)((next[c] - prev[c]) * (int64_t)in_pos >> 16));
		in_pos += in_step;
	}
	return n;
}

/*
 * INT 66h, AH = 0: is there sound? AX = 0100h. 1: open, BX = rate, CL = 8 or 16 bits (unsigned
 * or signed), CH = channels. 2: write CX frames at DX, returns the number that fitted in AX.
 * 3: AX = frames of the opened rate that still have to be played. 4: stop.
 * 5: tone of BX Hz for CX ms; returns at once. The carry flag is set after an error.
 */
void int66(struct frame *f)
{
	unsigned bx = f->a1 & 0xffff, cx = f->a2 & 0xffff;
	uint64_t now;

	switch (f->a0 >> 8 & 0xff) {
	case 0:
		f->a0 = running ? 0x0100 : 0;
		return;
	case 1:
		if (!running || bx < 1000 || ((cx & 0xff) != 8 && (cx & 0xff) != 16) || cx >> 8 < 1 || cx >> 8 > 2)
			break;
		sound_stop();
		in_step = ((uint64_t)bx << 16) / RATE;
		in_bits = cx & 0xff, in_channels = cx >> 8;
		f->a0 = 0, f->a6 = 0;
		return;
	case 2:
		if (!running)
			break;
		f->a0 = sound_write((const void *)f->a3, cx), f->a6 = 0;
		return;
	case 3:
		if (!running)
			break;
		service();
		now = played();
		f->a0 = written > now ? (written - now) * in_step >> 16 : 0, f->a6 = 0;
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
