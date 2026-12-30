// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * HDMI of the JH7110: the display controller DC8200 and the HDMI transmitter with its PHY, always 60 Hz.
 * Registers: docs/video-and-sound.md.
 */
#include "kernel.h"
#include "jh7110.h"

#define PMU	((volatile uint32_t *)0x17030000)
#define SYSCRG	((volatile uint32_t *)0x13020000)
#define PINS	((volatile uint32_t *)0x13040000)
#define DC	((volatile uint32_t *)0x29400000)	/* display controller DC8200 */
#define HDMI	((volatile uint32_t *)0x29590000)	/* registers of 8 bits, 4 bytes apart */
#define SYSCON	((volatile uint32_t *)0x295b0000)
#define VOUTCRG	((volatile uint32_t *)0x295c0000)
#define L2FLUSH	((volatile uint64_t *)0x02010200)
#define UNCACHED 0x400000000ul				/* RAM again, not through the cache */
#define ON	(1u << 31)

enum { MAX_W = 1280, MAX_H = 1024 };

/* an HDMI signal: visible, front porch, sync, back porch */
struct signal {
	uint16_t w, hfp, hsync, hbp, h, vfp, vsync, vbp;
	uint8_t positive;			/* both syncs */
	uint8_t pre_pll[9];			/* registers 1A1-1A6 and 1D1-1D3 */
	uint8_t post_pll[3];			/* 1AB-1AD */
	uint32_t khz;
};
static const struct signal signals[] = {
	{ 640, 16, 96, 48, 480, 10, 2, 33, 0, { 0x01, 0x40, 0x64, 0x2f, 0x6c, 0x64, 0xcc, 0xcc, 0xcd }, { 1, 0x50, 0x0d }, 25200 },
	{ 800, 40, 128, 88, 600, 1, 4, 23, 1, { 0x01, 0x70, 0x50, 0x2a, 0x4c, 0x42 }, { 1, 0x14, 0x01 }, 40000 },
	{ 1024, 24, 136, 160, 768, 3, 6, 29, 0, { 0x01, 0x70, 0x82, 0x2a, 0x0c, 0x42 }, { 1, 0x14, 0x01 }, 65000 },
	{ 1280, 110, 40, 220, 720, 5, 5, 20, 1, { 0x01, 0x70, 0x63, 0x1a, 0x41, 0x64 }, { 1, 0x14, 0x01 }, 74250 },
	{ 1280, 48, 112, 248, 1024, 1, 3, 38, 1, { 0x01, 0x70, 0x5a, 0x30, 0x05, 0x42 }, { 1, 0x14, 0x01 }, 108000 },
};
static const struct signal *hdmi = &signals[0];	/* now on the cable */


static uint32_t memory[MAX_H * MAX_W] __attribute__((aligned(4096)));
struct display display = { NULL, 640, 480 };	/* memory, but uncached: nothing to do after drawing */
const char display_name[] = "RISC-V DOS, JH7110 HDMI";
void display_update(int y, int lines) { (void)y, (void)lines; }

static void delay_ms(int ms)
{
	for (uint64_t t = csr_read(time); csr_read(time) - t < ms * TIMER_MS;)
		;
}

static int wait_bits(volatile uint32_t *reg, uint32_t bits)
{
	for (uint64_t t = csr_read(time); csr_read(time) - t < 100 * TIMER_MS;)
		if ((*reg & bits) == bits)
			return 0;
	return -1;
}

static int set_signal(const struct signal *m);

static int start(void)
{
	/* power, clocks and resets; without them the CPU hangs at the first access */
	if (!(PMU[0x80 / 4] & 0x10)) {
		PMU[0x0c / 4] = 0x10;
		PMU[0x44 / 4] = 0xff;
		PMU[0x44 / 4] = 0x05;
		PMU[0x44 / 4] = 0x50;
		if (wait_bits(&PMU[0x80 / 4], 0x10))
			return -1;
		delay_ms(50);
	}
	SYSCRG[0xf0 / 4] |= ON;
	SYSCRG[0x2f8 / 4] &= ~(1u << 26);
	if (wait_bits(&SYSCRG[0x308 / 4], 1u << 26))
		return -1;
	SYSCRG[0xe8 / 4] |= ON;
	SYSCRG[0xf8 / 4] |= ON;
	SYSCRG[0xf4 / 4] |= ON;
	SYSCRG[0xfc / 4] |= ON;
	SYSCRG[0x2fc / 4] &= ~(1u << 11);
	if (wait_bits(&SYSCRG[0x30c / 4], 1u << 11))
		return -1;
	for (int i = 4; i <= 6; i++)
		VOUTCRG[i] |= ON;
	for (int i = 15; i <= 17; i++)
		VOUTCRG[i] |= ON;
	VOUTCRG[0x48 / 4] &= ~0x207u;
	if (wait_bits(&VOUTCRG[0x4c / 4], 0x207) || DC[0x20 / 4] != 0x8200)
		return -1;

	/* GPIO15 is the "a screen is connected" signal */
	PINS[0x15c / 4] |= 1;
	PINS[0x0c / 4] = (PINS[0x0c / 4] & 0x00ffffff) | 1u << 24;
	PINS[0x88 / 4] = (PINS[0x88 / 4] & ~0xffu) | 17;

	SYSCON[1] = (SYSCON[1] & ~(0x3fu << 25)) | 0x0c000000;
	SYSCON[2] &= ~(1u << 4);

	HDMI[0] |= 1 << 5;
	delay_ms(1);
	HDMI[0] |= 1 << 6;
	delay_ms(1);
	HDMI[0] = (HDMI[0] & ~4u) | 0x11;
	HDMI[0x52] = 0;				/* DVI: a picture only; sound.c changes it */
	return set_signal(&signals[0]);
}

static int set_signal(const struct signal *m)
{
	static const uint16_t pre[] = { 0x1a1, 0x1a2, 0x1a3, 0x1a4, 0x1a5, 0x1a6, 0x1d1, 0x1d2, 0x1d3 };
	const unsigned htotal = m->w + m->hfp + m->hsync + m->hbp, vtotal = m->h + m->vfp + m->vsync + m->vbp;
	const unsigned hstart = m->w + m->hfp, vstart = m->h + m->vfp;
	const uint32_t sync = m->positive ? 1u << 30 : 3u << 30;
	const uint32_t dc[][2] = {
		{ 0x1430, htotal << 16 | m->w }, { 0x1438, sync | (hstart + m->hsync) << 15 | hstart },
		{ 0x1440, vtotal << 16 | m->h }, { 0x1448, sync | (vstart + m->vsync) << 15 | vstart },
		{ 0x1518, 5 << 26 }, { 0x1400, (uint64_t)memory }, { 0x1408, m->w * 4 },	/* X8R8G8B8, bytes per line */
		{ 0x24d8, 0 }, { 0x24e0, m->h << 15 | m->w }, { 0x1810, m->h << 15 | m->w }, { 0x2510, 2 },
		{ 0x1cc0, 0x3000 }, { 0x1cd0, 0 }, { 0x14b8, 5 }, { 0x1418, 0x1111 },
		{ 0x1ccc, 1 }, { 0x2518, 1 },
	};
	const uint16_t timing[] = { htotal, htotal - m->w, m->hsync + m->hbp, m->hsync, vtotal };

	hdmi = m;
	HDMI[0x05] = 3;				/* no picture and sound for now */
	DC[0x1ccc / 4] = 0;			/* stop: it does not take a new size while it runs */
	DC[0x2518 / 4] = 1;
	delay_ms(20);
	HDMI[0] |= 2;				/* off while we change it */
	HDMI[0xe2] = HDMI[0xe3] = HDMI[0xe1] = 0;
	HDMI[0xe0] = 0x15;
	HDMI[0x1b0] |= 4;
	HDMI[0x1cc] = 0x0f;
	HDMI[0x1a0] = (HDMI[0x1a0] & ~2u) | 1;
	for (unsigned i = 0; i < sizeof(pre) / 2; i++)
		HDMI[pre[i]] = m->pre_pll[i];
	HDMI[0x1a0] &= ~1u;
	if (wait_bits(&HDMI[0x1a9], 1))
		return -1;
	for (int i = 0; i < 3; i++)
		HDMI[0x1ab + i] = m->post_pll[i];
	HDMI[0x1aa] = 0x0e;
	if (wait_bits(&HDMI[0x1af], 1))
		return -1;
	HDMI[0x1b4] = 0x07;
	HDMI[0x1be] = 0x71;
	HDMI[0x1b2] = 0x8f;
	delay_ms(50);
	HDMI[0xce] = 0;
	HDMI[0xce] = 1;
	VOUTCRG[0x1c / 4] = VOUTCRG[0x20 / 4] = ON | 1u << 24;	/* pixel clock from this PLL */

	for (unsigned i = 0; i < sizeof(dc) / 8; i++)
		DC[dc[i][0] / 4] = dc[i][1];

	HDMI[0x08] = m->positive ? 0x0d : 0x01;
	for (unsigned i = 0; i < 5; i++)
		HDMI[0x09 + 2 * i] = timing[i] & 0xff, HDMI[0x0a + 2 * i] = timing[i] >> 8;
	HDMI[0x13] = vtotal - m->h;
	HDMI[0x14] = m->vsync + m->vbp;
	HDMI[0x15] = m->vsync;
	HDMI[0xed] = 0x1e;
	HDMI[0xe7] = 0x2c;
	HDMI[0xe8] = 0x01;
	HDMI[0x01] = 0x01;
	HDMI[0x02] = 0x30;
	HDMI[0x04] = 0x18;
	HDMI[0x03] = (HDMI[0x03] & ~0x80u) | 1;
	HDMI[0xc9] = 0x10;
	HDMI[0x05] = 0;
	HDMI[0] &= ~2u;
	return 0;
}

void display_init(void)
{
	/* the zeros of .bss may still be in the cache; they must not arrive over the picture later */
	asm volatile("fence iorw, iorw");
	for (uint64_t p = (uint64_t)memory; p < (uint64_t)memory + sizeof(memory); p += 64)
		*L2FLUSH = p;
	asm volatile("fence iorw, iorw");
	display.fb = (void *)((uint64_t)memory + UNCACHED);
	for (unsigned i = 0; i < sizeof(memory) / 8; i++)
		display.fb[i] = 0;
	if (start()) {
		display.fb = NULL;
		kprintf("HDMI: does not start\n");
		return;
	}
	kprintf("HDMI: 640x480, %s\n", HDMI[0xc8] & 0x80 ? "screen connected" : "no screen connected");
}

/* the smallest signal that the picture fits in */
int display_size(int w, int h)
{
	const struct signal *m = signals;

	while (m->w < w || m->h < h)
		m++;
	if (m == hdmi)
		return 1;
	if (set_signal(m)) {
		set_signal(&signals[0]);
		m = NULL;
	}
	display.w = hdmi->w, display.h = hdmi->h;
	sound_clock(hdmi->khz, hdmi->h);
	return m != NULL;
}

/* start of the time that the screen is not drawn */
void display_wait_blank(void)
{
	uint64_t t = csr_read(time);

	DC[0x14 / 4] = 1;
	(void)DC[0x10 / 4];			/* reading clears it */
	while (!(DC[0x10 / 4] & 1) && csr_read(time) - t < 25 * TIMER_MS)
		;
}
