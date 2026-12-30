// SPDX-License-Identifier: GPL-2.0-or-later
/* The network for programs, on top of net.c of the board. See docs/network.md */
#include "kernel.h"

static uint8_t config[64];		/* kept for the programs: see lib/include/net.h */
static unsigned config_size;
struct net net;

/*
 * INT 60h, with the function numbers of a packet driver where they exist. Pointers are in SI and DI.
 * AH = 1: AX = 0, BX = version, CL = number of functions, CH = class (1: Ethernet), DX = type
 * AH = 4: send the CX bytes at SI: a whole Ethernet frame without checksum
 * AH = 6: copy our address of 6 bytes to DI, CX = 6
 * New, instead of a function that the driver calls:
 * AH = F0h: AX = speed in Mbit/s or 0 (no cable), BX = 1 for full duplex
 * AH = F1h: next received frame to DI, CX = size of the buffer; CX = size of the frame, 0 = there is none
 * AH = F2h: forget all frames that were received
 * AH = F3h: AL = 0 get, 1 set: CX bytes (at most 64) at DI that the driver keeps, for the IP address
 * The carry flag is set after an error, with DH = 12 (cannot send) or 11 (no such function)
 */
void int60(struct frame *f)
{
	unsigned cx = f->a2 & 0xffff, n;

	f->a6 = 0;
	switch (net.present ? f->a0 >> 8 & 0xff : 0) {
	case 0x01:
		f->a0 = 0, f->a1 = 1, f->a2 = 1 << 8, f->a3 = 1;
		return;
	case 0x04:
		if (net_send((const void *)f->a4, cx))
			f->a3 = 12 << 8, f->a6 = 1;
		return;
	case 0x06:
		memcpy((void *)f->a5, net.address, 6);
		f->a2 = 6;
		return;
	case 0xf0:
		f->a0 = net.speed, f->a1 = net.duplex;
		return;
	case 0xf1:
		f->a2 = net_receive((void *)f->a5, cx);
		return;
	case 0xf2:
		for (n = 0; n < 256 && net_receive(NULL, 0); n++)
			;
		return;
	case 0xf3:
		if (f->a0 & 1) {
			config_size = cx < sizeof(config) ? cx : sizeof(config);
			memcpy(config, (const void *)f->a5, config_size);
		} else {
			n = cx < config_size ? cx : config_size;
			memcpy((void *)f->a5, config, n);
			f->a2 = n;
		}
		return;
	}
	f->a3 = 11 << 8, f->a6 = 1;
}
