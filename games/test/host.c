// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Test tool, only for Linux: doomgeneric for this computer, without a window. It writes the same
 * frames.txt and *.raw files as dosrun.c and has the same clock, so the results can be compared.
 *
 *   host OUTDIR FIRST LAST STEP MAX [Doom arguments]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "doomgeneric.h"
#include "doomtype.h"
#include "i_video.h"

static uint64_t vtime = 1000000;
static unsigned long frame, first, last, step, max;
static const char *out;
static FILE *list;

void DG_Init() { }

void DG_DrawFrame()
{
	uint8_t pal[768];
	uint64_t h = 14695981039346656037ul, k = h;

	for (int i = 0; i < 256; i++)
		pal[i * 3] = colors[i].r >> 2, pal[i * 3 + 1] = colors[i].g >> 2, pal[i * 3 + 2] = colors[i].b >> 2;
	frame++;
	vtime += 28572;
	for (int i = 0; i < 768; i++)
		k = (k ^ pal[i]) * 1099511628211ul;
	for (int i = 0; i < 64000; i++)
		h = (h ^ DG_ScreenBuffer[i]) * 1099511628211ul;
	fprintf(list, "%lu %016lx %016lx\n", frame, (unsigned long)k, (unsigned long)h);
	if (frame >= first && frame <= last && (frame - first) % step == 0) {
		char name[600];
		FILE *f;
		snprintf(name, sizeof(name), "%s/f%06lu.raw", out, frame);
		f = fopen(name, "wb");
		fwrite(pal, 1, 768, f);
		fwrite(DG_ScreenBuffer, 1, 64000, f);
		fclose(f);
	}
	if (frame >= max) {
		fclose(list);
		_Exit(0);
	}
}

void DG_SleepMs(uint32_t ms) { vtime += ms * 1000; }
uint32_t DG_GetTicksMs() { return (vtime - 1000000) / 1000 + 1; }
int DG_GetKey(int *pressed, unsigned char *key) { (void)pressed, (void)key; return 0; }
void DG_SetWindowTitle(const char *t) { (void)t; }

int main(int argc, char **argv)
{
	char name[600];

	if (argc < 6)
		return 2;
	out = argv[1], first = atol(argv[2]), last = atol(argv[3]), step = atol(argv[4]), max = atol(argv[5]);
	snprintf(name, sizeof(name), "%s/frames.txt", out);
	list = fopen(name, "w");
	if (!list)
		return 2;
	argv[5] = argv[0];
	doomgeneric_Create(argc - 5, argv + 5);
	for (;;)
		doomgeneric_Tick();
}
