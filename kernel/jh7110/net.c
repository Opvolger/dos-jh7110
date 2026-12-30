// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Ethernet: controller 0 of the JH7110 (Synopsys DesignWare MAC 5.20) with a Motorcomm YT8531 PHY.
 * Only whole frames; TCP/IP is in the programs. No interrupts: the controller fills a ring of
 * buffers, and programs ask for the next frame with INT 60h. See docs/network.md.
 */
#include "kernel.h"

#define SYSCRG	((volatile uint32_t *)0x13020000)
#define AONCRG	((volatile uint32_t *)0x17000000)
#define AONSYS	((volatile uint32_t *)0x17010000)
#define REG(r)	(*(volatile uint32_t *)(0x16030000ul + (r)))
#define ON	(1u << 31)

enum {
	MAC_CONFIG = 0, MAC_FILTER = 8, MAC_RXQ = 0xa0, MAC_FEATURE1 = 0x120, MDIO_ADDR = 0x200, MDIO_DATA = 0x204,
	MAC_ADDR_HI = 0x300, MAC_ADDR_LO = 0x304, MTL_TX = 0xd00, MTL_RX = 0xd30,
	DMA_MODE = 0x1000, DMA_BUS = 0x1004, CH_TX = 0x1104, CH_RX = 0x1108, CH_TX_LIST_HI = 0x1110, CH_TX_LIST = 0x1114,
	CH_RX_LIST_HI = 0x1118, CH_RX_LIST = 0x111c, CH_TX_TAIL = 0x1120, CH_RX_TAIL = 0x1128,
	CH_TX_COUNT = 0x112c, CH_RX_COUNT = 0x1130, CH_STATUS = 0x1160,
};
#define MAC_RE		1u
#define MAC_TE		2u
#define MAC_DUPLEX	(1u << 13)
#define MAC_100		(1u << 14)		/* with MAC_MII: 100 and not 10 Mbit/s */
#define MAC_MII		(1u << 15)
#define MAC_STRIP	(3u << 20)		/* no checksum at the end of received frames */

/* descriptors: address, address high, length (send), flags */
#define OWN		(1u << 31)		/* the controller has it */
#define FIRST		(1u << 29)
#define LAST		(1u << 28)
#define BUFFER1		(1u << 24)
#define CONTEXT		(1u << 30)
#define ERRORS		(1u << 15)

enum { RX = 128, TX = 32, BUFFER = 1536, FRAME = 1514 };
static volatile uint32_t rx[RX][4] __attribute__((aligned(64))), tx[TX][4] __attribute__((aligned(64)));
static uint8_t rx_data[RX][BUFFER] __attribute__((aligned(64))), tx_data[TX][BUFFER] __attribute__((aligned(64)));
static unsigned rx_pos, tx_pos;


static int wait_clear(unsigned reg, uint32_t bits, unsigned us)
{
	for (uint64_t t = csr_read(time); csr_read(time) - t < 4ul * us;)
		if (!(REG(reg) & bits))
			return 0;
	return -1;
}

/* ---- the PHY: registers over two wires, about 30 us each ---- */

#define MDIO_CLOCK (5u << 8)			/* the slowest one that fits the bus clock */

static int phy_read(unsigned reg)
{
	if (wait_clear(MDIO_ADDR, 1, 1000))
		return -1;
	REG(MDIO_ADDR) = reg << 16 | MDIO_CLOCK | 3 << 2 | 1;
	if (wait_clear(MDIO_ADDR, 1, 1000))
		return -1;
	return REG(MDIO_DATA) & 0xffff;
}

static void phy_write(unsigned reg, unsigned value)
{
	if (wait_clear(MDIO_ADDR, 1, 1000))
		return;
	REG(MDIO_DATA) = value;
	REG(MDIO_ADDR) = reg << 16 | MDIO_CLOCK | 1 << 2 | 1;
	wait_clear(MDIO_ADDR, 1, 1000);
}

/* extended register: change the bits of mask */
static void phy_ext(unsigned reg, unsigned mask, unsigned value)
{
	int old;

	phy_write(0x1e, reg);
	old = phy_read(0x1f);
	if (old < 0)
		return;
	phy_write(0x1e, reg);
	phy_write(0x1f, (old & ~mask) | value);
}

/* ---- the controller ---- */

static void mac_stop(void)
{
	REG(CH_TX) &= ~1u;
	REG(MAC_CONFIG) &= ~(MAC_RE | MAC_TE);
	REG(CH_RX) &= ~1u;
	net.speed = 0;
}

static void rx_give(unsigned i)
{
	rx[i][0] = (uint64_t)rx_data[i];
	rx[i][1] = (uint64_t)rx_data[i] >> 32;
	rx[i][2] = 0;
	asm volatile("fence rw, rw");
	rx[i][3] = OWN | BUFFER1;
}

/* there is a link: start from nothing. The reset needs the clock of the PHY, so not before */
static int mac_start(unsigned mbit, int full)
{
	uint32_t fifo;

	REG(DMA_MODE) = 1;
	if (wait_clear(DMA_MODE, 1, 2000)) {
		static int told;
		if (!told++)
			kprintf("Network: the controller does not reset\n");
		return -1;
	}
	REG(DMA_BUS) = 3u << 24 | 3u << 16 | 7u << 1;	/* bursts up to 16, 4 at the same time */
	REG(MAC_ADDR_HI) = ON | net.address[5] << 8 | net.address[4];
	REG(MAC_ADDR_LO) = (uint32_t)net.address[3] << 24 | net.address[2] << 16 | net.address[1] << 8 | net.address[0];
	REG(MAC_FILTER) = 0;				/* our address and broadcasts */
	REG(MAC_RXQ) = 2;
	fifo = REG(MAC_FEATURE1);			/* sizes of the FIFOs: 128 << n bytes */
	REG(MTL_TX) = ((128u << (fifo >> 6 & 31)) / 256 - 1) << 16 | 2 << 2 | 2;	/* whole frames */
	REG(MTL_RX) = ((128u << (fifo & 31)) / 256 - 1) << 20 | 1 << 5;

	for (unsigned i = 0; i < RX; i++)
		rx_give(i);
	for (unsigned i = 0; i < TX; i++)
		tx[i][3] = 0;
	rx_pos = tx_pos = 0;
	asm volatile("fence iorw, iorw");
	REG(CH_TX_LIST_HI) = (uint64_t)tx >> 32;
	REG(CH_TX_LIST) = (uint64_t)tx;
	REG(CH_TX_TAIL) = (uint64_t)tx;
	REG(CH_TX_COUNT) = TX - 1;
	REG(CH_RX_LIST_HI) = (uint64_t)rx >> 32;
	REG(CH_RX_LIST) = (uint64_t)rx;
	REG(CH_RX_COUNT) = RX - 1;
	REG(CH_TX) = 16u << 16 | 1u << 4 | 1;
	REG(CH_RX) = 16u << 16 | BUFFER << 1 | 1;
	REG(MAC_CONFIG) = MAC_STRIP | (mbit == 1000 ? 0 : mbit == 100 ? MAC_MII | MAC_100 : MAC_MII)
		| (full ? MAC_DUPLEX : 0) | MAC_TE | MAC_RE;
	REG(CH_RX_TAIL) = (uint64_t)&rx[RX - 1];
	net.speed = mbit, net.duplex = full;
	return 0;
}

/* from the clock interrupt: look every half second if the cable is there */
void net_tick(void)
{
	static unsigned count;
	int s;
	unsigned mbit = 0;

	if (!net.present || ++count % 9)
		return;
	s = phy_read(0x11);
	if (s < 0)
		return;
	if ((s & 0xc00) == 0xc00 && s >> 14 != 3)		/* link, and speed found */
		mbit = s >> 14 == 2 ? 1000 : s >> 14 == 1 ? 100 : 10;
	if (mbit == net.speed && (!mbit || (s >> 13 & 1) == net.duplex))
		return;
	if (net.speed)
		mac_stop();
	if (mbit) {
		phy_ext(0xa003, 1 << 14, mbit >= 100 ? 1 << 14 : 0);	/* the clock to the PHY upside down */
		mac_start(mbit, s >> 13 & 1);
	}
}

void net_init(const uint8_t *mac)
{
	static const uint8_t clocks[] = { 108, 109, 111 };
	int id, v, low;

	for (unsigned i = 0; i < sizeof(clocks); i++)
		SYSCRG[clocks[i]] |= ON;
	AONCRG[2] |= ON;
	AONCRG[3] |= ON;
	AONSYS[0xc / 4] = (AONSYS[0xc / 4] & ~(7u << 18)) | 1u << 18;		/* RGMII */
	AONCRG[5] = (AONCRG[5] & ~(0x3fu << 24)) | ON | 1u << 24;		/* send with the clock of the PHY */
	AONCRG[0x38 / 4] &= ~3u;
	for (uint64_t t = csr_read(time); (AONCRG[0x3c / 4] & 3) != 3;)
		if (csr_read(time) - t > 40000) {
			kprintf("Network: controller stays in reset\n");
			return;
		}

	v = phy_read(2), low = phy_read(3);
	id = v << 16 | low;
	if (v < 0 || low < 0 || id != 0x4f51e91b) {
		kprintf("Network: no YT8531 PHY (id %x)\n", id);
		return;
	}
	if (!mac || (mac[0] & 1) || !(mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5])) {
		kprintf("Network: U-Boot gave no address\n");
		return;
	}
	memcpy(net.address, mac, 6);

	/* as in the device tree of the VisionFive 2 Lite: 1.5 ns delay both ways, strength of the signals */
	phy_ext(0xa001, 1 << 8, 0);
	phy_ext(0xa003, 15 << 10 | 15, 10 << 10 | 10);
	phy_write(0x1e, 0xa001);
	v = phy_read(0x1f);
	if ((v >> 4 & 3) == 0)
		phy_ext(0xa010, 7 << 13 | 1 << 12 | 3 << 4, 3 << 13 | 3 << 4);
	else							/* 1.8 V */
		phy_ext(0xa010, 7 << 13 | 1 << 12 | 3 << 4, 6 << 13 | 3 << 4);
	v = phy_read(0);
	if (v & (1 << 11 | 1 << 10) || !(v & 1 << 12))		/* asleep, or not negotiating */
		phy_write(0, 1 << 12 | 1 << 9);
	net.present = 1;
	kprintf("Network: YT8531\n");
}

/* before a restart: it must not write to memory any more */
void net_stop(void)
{
	if (net.present && net.speed)
		mac_stop();
	net.present = 0;
}

int net_send(const void *data, unsigned size)
{
	volatile uint32_t *d = tx[tx_pos];

	if (!net.speed || size < 14 || size > FRAME)
		return -1;
	for (uint64_t t = csr_read(time); d[3] & OWN;)		/* all in use: 32 frames take 0.4 ms at 1 Gbit/s */
		if (csr_read(time) - t > 4 * 50000)
			return -1;
	memcpy(tx_data[tx_pos], data, size);
	d[0] = (uint64_t)tx_data[tx_pos];
	d[1] = (uint64_t)tx_data[tx_pos] >> 32;
	d[2] = size;
	asm volatile("fence rw, rw");
	d[3] = OWN | FIRST | LAST | size;
	asm volatile("fence iorw, iorw");
	tx_pos = (tx_pos + 1) % TX;
	REG(CH_TX_TAIL) = (uint64_t)tx[tx_pos];
	return 0;
}

unsigned net_receive(void *data, unsigned max)
{
	unsigned size = 0;

	for (unsigned n = 0; net.speed && !size && n < RX; n++) {
		uint32_t flags = rx[rx_pos][3];

		if (flags & OWN)
			break;
		asm volatile("fence rw, rw");
		if ((flags & (FIRST | LAST | CONTEXT | ERRORS)) == (FIRST | LAST)) {
			size = flags & 0x7fff;
			if (size > BUFFER || (data && size > max))
				size = 0;
			else if (data)
				memcpy(data, rx_data[rx_pos], size);
		}
		rx_give(rx_pos);
		asm volatile("fence iorw, iorw");
		REG(CH_RX_TAIL) = (uint64_t)&rx[rx_pos];
		rx_pos = (rx_pos + 1) % RX;
	}
	return size;
}
