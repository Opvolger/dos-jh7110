// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * HDMI of the SpacemiT K1: the display unit "Saturn" (only the path that ends in HDMI) and the transmitter
 * with its PLL, always 60 Hz. U-Boot has switched on power and clocks and shows 1920x1080.
 * From the U-Boot and Linux of SpacemiT (spacemit_dpu.c, spacemit_hdmi.c, dpu_saturn.c); see docs/milkv-jupiter.md.
 */
#include "k1.h"

#define DPU(r) REG(0xc0440000 + (r))
#define HDMI(r) REG(0xc0400500 + (r))

/* an HDMI signal: visible, front porch, sync, back porch */
struct signal {
	uint16_t w, hfp, hsync, hbp, h, vfp, vsync, vbp;
	uint8_t positive;			/* both syncs */
	uint32_t khz;
};
/* 640x480 is normally 25.2 MHz with 800 pixels for a line, but then the sound breaks off all the time, and also with
   27.7 MHz and 880 pixels. A line takes as long as normal */
static const struct signal signals[] = {
	{ 640, 32, 96, 192, 480, 10, 2, 33, 0, 30240 },
	{ 800, 40, 128, 88, 600, 1, 4, 23, 1, 40000 },
	{ 1024, 24, 136, 160, 768, 3, 6, 29, 0, 65000 },
	{ 1280, 110, 40, 220, 720, 5, 5, 20, 1, 74250 },
	{ 1280, 48, 112, 248, 1024, 1, 3, 38, 1, 108000 },
};
static const struct signal *hdmi;		/* now on the cable */

static uint32_t memory[MAX_H * MAX_W] __attribute__((aligned(4096)));
struct display display = { NULL, 640, 480 };
const char display_name[] = "RISC-V DOS, K1 HDMI";

void display_update(int y, int lines)
{
	if (display.fb)
		cache_clean((uint32_t *)display.fb + y * display.w, (size_t)lines * display.w * 4);
}

static int wait_zero(volatile uint32_t *reg, uint32_t bits, int ms)
{
	for (uint64_t t = csr_read(time); csr_read(time) - t < ms * TIMER_MS;)
		if (!(*reg & bits))
			return 0;
	return -1;
}

/* The bits on the cable: 10 for each pixel and colour. The PLL makes 24 MHz * (1 or 2) * n, and divides that by 1 to 8 */
static int set_pll(uint32_t khz)
{
	static const uint16_t range[] = { 1830, 2030, 2275, 2520, 2765, 3015, 3260 };	/* MHz */
	uint32_t mbit = khz / 100, vco;
	int div = mbit < 425 ? 3 : mbit < 850 ? 2 : mbit < 1700 ? 1 : 0, twice, band = 0, n, part;

	vco = mbit << div;
	twice = vco >= 2700;
	while (band < 7 && vco >= range[band])
		band++;
	n = (vco + 12 * (1 + twice)) / (24 * (1 + twice));
	part = ((int64_t)vco - n * 24 * (1 + twice)) * (1 << 19) / (24 * (1 + twice));	/* the rest, n or less than half */

	HDMI(0xe4) = 0;
	delay_us(100);
	HDMI(0xe0) = (0xae5c410f & ~(3u << 29 | 15u << 18 | 3u << 14)) | 1u << 29 | 7u << 18;
	HDMI(0x34) = 0x4d;			/* 8 bits per colour */
	HDMI(0xe8) = 0x20200000 | (part & 0x1fffff);
	HDMI(0xec) = 0x508d4000 | twice << 20 | band << 8 | n;
	HDMI(0xf0) = 0x801 | div << 5;
	HDMI(0xe4) = 3;
	for (int i = 0; i < 1000 && !(HDMI(0xe4) & 1 << 16); i++)
		delay_us(100);
	HDMI(0x28) = 0x1c208000;
	return HDMI(0xe4) & 1 << 16 ? 0 : -1;
}

static int set_signal(const struct signal *m)
{
	const uint32_t size = m->h << 16 | m->w, last = m->w - 1;
	const uint32_t dpu[][2] = {
		{ 0xa1c, 0x2223 },
		/* the signal */
		{ 0x18000, size }, { 0x18018, 0x20 }, { 0x1807c, 0x100 }, { 0x18080, m->hbp << 16 | m->hfp },
		{ 0x18084, m->vbp << 16 | m->vfp },
		{ 0x18088, m->positive << 28 | m->vsync << 16 | m->positive << 12 | m->hsync },
		{ 0x1808c, size }, { 0x18090, 2 },
		/* the picture in the RAM: X8R8G8B8, bytes per line, all of it */
		{ 0xd80, 0x202040 }, { 0xda0, (uint64_t)memory }, { 0xda4, (uint64_t)memory >> 32 }, { 0xdb8, m->w * 4 },
		{ 0xdbc, size }, { 0xdc0, 0 }, { 0xdc4, (m->h - 1) << 16 | last }, { 0xdf0, 4 },
		/* one layer, over the whole screen */
		{ 0x4c00, m->w << 8 | 1 }, { 0x4c04, m->h }, { 0x4c10, 0xff0000 }, { 0x4c14, 0xff }, { 0x4c38, 7 },
		{ 0x4c48, 0 }, { 0x4c4c, last << 16 }, { 0x4c50, m->h - 1 }, { 0x4c54, 0xff0000 },
		{ 0x560, 0x40008 }, { 0x588, 0x821 }, { 0x56c, 1 }, { 0x58c, 1 },	/* start */
	};
	int bad;

	hdmi = m;
	wait_zero(&DPU(0x56c), 1, 50);		/* the last change is still waiting for the end of a picture */
	DPU(0x18018) = 0;			/* stop */
	DPU(0x560) = 0;
	DPU(0x56c) = 1;
	wait_zero(&DPU(0x56c), 1, 50);
	bad = set_pll(m->khz);
	for (unsigned i = 0; i < sizeof(dpu) / 8; i++)
		DPU(dpu[i][0]) = dpu[i][1];
	return bad;
}

void display_init(void)
{
	/* in reset, or without a clock or power, the CPU would hang at the first access */
	if ((REG(APMU + 0x1b8) & 0x201) != 0x201) {
		kprintf("HDMI: U-Boot has not switched it on\n");
		return;
	}
	display.fb = (void *)memory;
	display_update(0, MAX_H * MAX_W / display.w);
	if (set_signal(&signals[0]))
		kprintf("HDMI: the PLL does not lock\n");
	kprintf("HDMI: 640x480, %s\n", HDMI(0x0c) & 0x1000 ? "screen connected" : "no screen connected");
}

/* the smallest signal that the picture fits in */
int display_size(int w, int h)
{
	const struct signal *m = signals;
	int bad = 0;

	while (m->w < w || m->h < h)
		m++;
	if (m == hdmi)
		return 1;
	if (set_signal(m)) {
		bad = 1;
		set_signal(&signals[0]);
	}
	display.w = hdmi->w, display.h = hdmi->h;
	return !bad;
}

/* start of the time that the screen is not drawn */
void display_wait_blank(void)
{
	uint64_t t = csr_read(time);

	DPU(0x938) = 1;
	while (!(DPU(0x960) & 1) && csr_read(time) - t < 25 * TIMER_MS)
		;
}
