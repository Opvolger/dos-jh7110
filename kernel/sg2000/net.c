// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Ethernet of the SG2000: Synopsys DesignWare MAC 3.x with a PHY for 100 Mbit/s in the chip. U-Boot sets up the
 * PHY at each start (cvitek.c there), so only the controller is done here. INT 60h is as in ../jh7110/net.c.
 */
#include "sg2000.h"

#define REG(r)	REG32(0x04070000 + (r))
#define ON	(1u << 31)

enum {
	MAC_CONFIG = 0, MAC_FILTER = 4, MDIO_ADDR = 0x10, MDIO_DATA = 0x14, MAC_FLOW = 0x18, MAC_VERSION = 0x20,
	MAC_ADDR_HI = 0x40, MAC_ADDR_LO = 0x44,
	DMA_BUS = 0x1000, DMA_TX_POLL = 0x1004, DMA_RX_POLL = 0x1008, DMA_RX_LIST = 0x100c, DMA_TX_LIST = 0x1010,
	DMA_MODE = 0x1018, DMA_IRQ = 0x101c,
};
#define MAC_RE		(1u << 2)
#define MAC_TE		(1u << 3)
#define MAC_DUPLEX	(1u << 11)
#define MAC_100		(1u << 14)
#define MAC_MII		(1u << 15)		/* 10 or 100 Mbit/s */
#define DMA_RUN		(1u << 13 | 1u << 1)	/* send and receive */
#define DMA_WHOLE	(1u << 25 | 1u << 21)	/* whole frames in the FIFOs */

#define OWN		(1u << 31)		/* the controller has it */
#define RX_ERROR	(1u << 15)
#define RX_WHOLE	(1u << 9 | 1u << 8)	/* first and last part of a frame */
#define TX_WHOLE	(1u << 30 | 1u << 29)
#define CHAIN		(1u << 24)

enum { RX = 128, TX = 32, BUFFER = 1536, FRAME = 1514, CRC = 4 };
/* each in its own line of the cache */
struct descriptor {
	volatile uint32_t status, control, data, next;
} __attribute__((aligned(LINE)));
static struct descriptor rx[RX], tx[TX];
static uint8_t rx_data[RX][BUFFER] __attribute__((aligned(LINE))), tx_data[TX][BUFFER] __attribute__((aligned(LINE)));
static unsigned rx_pos, tx_pos;

static int phy = -1;			/* its address, or -1: no network */
static unsigned speed;			/* Mbit/s, or 0: no link */
static int duplex;
static uint8_t address[6];
static uint8_t config[64];		/* kept for the programs: see lib/include/net.h */
static unsigned config_size;

static int wait_clear(unsigned reg, uint32_t bits, unsigned us)
{
	for (uint64_t t = csr_read(time); REG(reg) & bits;)
		if (csr_read(time) - t > (uint64_t)us * TIMER_MS / 1000)
			return -1;
	return 0;
}

/* a register of the PHY: 32 us */
static int phy_read(unsigned at, unsigned reg)
{
	if (wait_clear(MDIO_ADDR, 1, 1000))
		return -1;
	REG(MDIO_ADDR) = at << 11 | reg << 6 | 5 << 2 | 1;	/* the bus clock of 250 MHz / 124 */
	if (wait_clear(MDIO_ADDR, 1, 1000))
		return -1;
	return REG(MDIO_DATA) & 0xffff;
}

static void mac_stop(void)
{
	REG(DMA_MODE) &= ~DMA_RUN;
	REG(MAC_CONFIG) &= ~(MAC_RE | MAC_TE);
	speed = 0;
}

/* The buffer must not be in the cache, or old data could be written over a new frame */
static void rx_give(unsigned i)
{
	cache_flush(rx_data[i], BUFFER);
	rx[i].status = OWN;
	cache_flush(&rx[i], LINE);
}

/* there is a link: start from nothing */
static void mac_start(unsigned mbit, int full)
{
	REG(DMA_BUS) = 1;
	REG(MAC_CONFIG) &= ~MAC_MII;		/* as U-Boot does, for the reset */
	if (wait_clear(DMA_BUS, 1, 5000)) {
		static int told;
		if (!told++)
			kprintf("Network: the controller does not reset\n");
		return;
	}
	REG(DMA_BUS) = 1u << 16 | 3u << 14 | 8u << 8;	/* bursts of 8; receiving goes first */
	REG(MAC_ADDR_HI) = address[5] << 8 | address[4];
	REG(MAC_ADDR_LO) = (uint32_t)address[3] << 24 | address[2] << 16 | address[1] << 8 | address[0];
	REG(MAC_FILTER) = 0;				/* our address and broadcasts */
	REG(MAC_FLOW) = 0;
	REG(DMA_IRQ) = 0;

	for (unsigned i = 0; i < RX; i++) {
		rx[i].control = CHAIN | BUFFER;
		rx[i].data = (uint64_t)rx_data[i];
		rx[i].next = (uint64_t)&rx[(i + 1) % RX];
		rx_give(i);
	}
	for (unsigned i = 0; i < TX; i++) {
		tx[i].status = 0;
		tx[i].data = (uint64_t)tx_data[i];
		tx[i].next = (uint64_t)&tx[(i + 1) % TX];
	}
	cache_flush(tx, sizeof(tx));
	rx_pos = tx_pos = 0;
	REG(DMA_RX_LIST) = (uint64_t)rx;
	REG(DMA_TX_LIST) = (uint64_t)tx;
	REG(DMA_MODE) = DMA_WHOLE | DMA_RUN;
	REG(MAC_CONFIG) = MAC_MII | (mbit == 100 ? MAC_100 : 0) | (full ? MAC_DUPLEX : 0) | MAC_TE | MAC_RE;
	mb();
	speed = mbit, duplex = full;
}

/* from the clock interrupt: look every half second if the cable is there */
void net_tick(void)
{
	static unsigned count;
	unsigned mbit = 0;
	int full = 0, s, modes;

	if (phy < 0 || ++count % 9)
		return;
	s = phy_read(phy, 1);
	if (s < 0)
		return;
	if (s & 4) {
		modes = phy_read(phy, 4) & phy_read(phy, 5);	/* what we offer, and the other side */
		if (modes < 0)
			return;
		mbit = modes & 0x180 ? 100 : modes & 0x60 ? 10 : 0;
		full = modes & 0x100 || (mbit == 10 && modes & 0x40);
	}
	if (mbit == speed && (!mbit || full == duplex))
		return;
	if (speed)
		mac_stop();
	if (mbit)
		mac_start(mbit, full);
}

/*
 * The board has no address of its own, and U-Boot makes up another one at each start (that it does not tell).
 * So make one from the number of the chip in its fuses, that stays the same: 02h = not from a manufacturer.
 */
static int address_from_chip(void)
{
	uint32_t a = REG32(0x0305010c), b = REG32(0x03050110);
	uint64_t h = 0xcbf29ce484222325;		/* FNV-1a */

	if (!a && !b)
		return -1;
	for (int i = 0; i < 8; i++)
		h = (h ^ ((i < 4 ? a : b) >> i % 4 * 8 & 0xff)) * 0x100000001b3;
	h ^= h >> 40;
	address[0] = 2;
	for (int i = 1; i < 6; i++)
		address[i] = h >> 8 * (i - 1);
	return 0;
}

void net_init(const uint8_t *mac)
{
	int id = 0;

	for (int i = 0; i < 32 && phy < 0; i++) {
		id = phy_read(i, 2) << 16 | phy_read(i, 3);
		if (id != 0 && id != -1)
			phy = i;
	}
	if (phy < 0) {
		kprintf("Network: no PHY\n");
		return;
	}
	if (mac && !(mac[0] & 3) && (mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5])) {
		memcpy(address, mac, 6);		/* a real one */
	} else if (address_from_chip()) {
		if (!mac || (mac[0] & 1)) {
			kprintf("Network: no address\n");
			phy = -1;
			return;
		}
		memcpy(address, mac, 6);
	}
	kprintf("Network: DWMAC %x, PHY %x\n", REG(MAC_VERSION) & 0xff, id);
}

/* before a restart: it must not write to memory any more */
void net_stop(void)
{
	if (phy >= 0 && speed)
		mac_stop();
	phy = -1;
}

static int send(const void *data, unsigned size)
{
	struct descriptor *d = &tx[tx_pos];

	if (!speed || size < 14 || size > FRAME)
		return -1;
	for (uint64_t t = csr_read(time);;) {		/* all in use: 32 frames take 4 ms at 100 Mbit/s */
		cache_flush(d, LINE);
		if (!(d->status & OWN))
			break;
		if (csr_read(time) - t > 50 * TIMER_MS)
			return -1;
		usb_sound_poll();
	}
	memcpy(tx_data[tx_pos], data, size);
	cache_clean(tx_data[tx_pos], size);
	d->control = TX_WHOLE | CHAIN | size;
	mb();
	d->status = OWN;
	cache_clean(d, LINE);
	tx_pos = (tx_pos + 1) % TX;
	REG(DMA_TX_POLL) = 1;
	return 0;
}

/* the next good frame; returns its size, or 0. Without data: throw it away */
static unsigned receive(void *data, unsigned max)
{
	unsigned size = 0;

	for (unsigned n = 0; speed && !size && n < RX; n++) {
		uint32_t status;

		cache_flush(&rx[rx_pos], LINE);
		status = rx[rx_pos].status;
		if (status & OWN)
			break;
		if ((status & (RX_WHOLE | RX_ERROR)) == RX_WHOLE) {
			size = status >> 16 & 0x3fff;
			size = size > CRC ? size - CRC : 0;
			if (size > FRAME || (data && size > max))
				size = 0;
			else if (data) {
				cache_flush(rx_data[rx_pos], size);
				memcpy(data, rx_data[rx_pos], size);
			}
		}
		rx_give(rx_pos);
		REG(DMA_RX_POLL) = 1;			/* it stops when all buffers are full */
		rx_pos = (rx_pos + 1) % RX;
	}
	return size;
}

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
	switch (phy >= 0 ? f->a0 >> 8 & 0xff : 0) {
	case 0x01:
		f->a0 = 0, f->a1 = 1, f->a2 = 1 << 8, f->a3 = 1;
		return;
	case 0x04:
		if (send((const void *)f->a4, cx))
			f->a3 = 12 << 8, f->a6 = 1;
		return;
	case 0x06:
		memcpy((void *)f->a5, address, 6);
		f->a2 = 6;
		return;
	case 0xf0:
		f->a0 = speed, f->a1 = duplex;
		return;
	case 0xf1:
		f->a2 = receive((void *)f->a5, cx);
		return;
	case 0xf2:
		for (n = 0; n < RX && receive(NULL, 0); n++)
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
