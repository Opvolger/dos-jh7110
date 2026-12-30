// SPDX-License-Identifier: GPL-2.0-or-later
/* No screen: text goes to the serial port only, and graphics modes exist but nobody sees them */
#include "kernel.h"

struct display display = { NULL, 640, 480 };
const char display_name[] = "no screen";
void display_init(void) { }
int display_size(int w, int h) { return display.w = w, display.h = h, 1; }
void display_update(int y, int lines) { (void)y, (void)lines; }
void display_wait_blank(void) { }
