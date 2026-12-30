// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * Ethernet 0 of the SpacemiT K1 with a Realtek RTL8211F PHY. The registers are from k1_emac.c of Linux 7.3.
 * No interrupts, as on the other boards. The controller does not look in the cache, and four descriptors share a
 * line of it: received buffers go back four at a time, and a frame is sent when the one before it is away.
 */
#include "k1.h"

#undef REG
#define REG(r)	(*(volatile uint32_t *)(0xcac80000ul + (r)))
#define SOC(a)	(*(volatile uint32_t *)(uint64_t)(a))
#define CTRL	SOC(APMU + 0x3e4)		/* clock, reset and kind of connection */
#define DELAY	SOC(APMU + 0x3e8)		/* extra delay of the clocks */

enum {
	DMA_CONFIG = 0, DMA_CONTROL = 4, DMA_IRQ = 0xc, DMA_TX_AUTO = 0x10, DMA_TX_POLL = 0x14, DMA_RX_POLL = 0x18,
	DMA_TX_LIST = 0x1c, DMA_RX_LIST = 0x20,
	MAC_CONTROL = 0x100, MAC_TX = 0x104, MAC_RX = 0x108, MAC_FRAME_MAX = 0x10c, MAC_TX_MAX = 0x110, MAC_RX_MAX = 0x114,
	MAC_FILTER = 0x118, MAC_ADDRESS = 0x120, MAC_HASH = 0x150, MDIO_CONTROL = 0x1a0, MDIO_DATA = 0x1a4,
	MAC_TX_FULL = 0x1c0, MAC_TX_START = 0x1c4, MAC_RX_START = 0x1c8, MAC_IRQ = 0x1e4,
};

#define OWN		(1u << 31)		/* the controller has it */
#define RX_WHOLE	(3u << 29)		/* first and last part of a frame */
#define RX_ERRORS	(15u << 20 | 1u << 15)
#define RING_END	(1u << 26)
#define TX_WHOLE	(3u << 29)

enum { RX = 128, TX = 32, BUFFER = 1536, FRAME = 1514, CRC = 4, LINE = 64, PHY = 1 };
struct descriptor { volatile uint32_t status, control, data, data2; };
#define IN_LINE (LINE / sizeof(struct descriptor))
static struct descriptor rx[RX] __attribute__((aligned(LINE))), tx[TX] __attribute__((aligned(LINE)));
static uint8_t rx_data[RX][BUFFER] __attribute__((aligned(LINE))), tx_data[BUFFER] __attribute__((aligned(LINE)));
static unsigned rx_pos, tx_pos;

/* a register of the PHY */
static int mdio(uint32_t what)
{
	REG(MDIO_CONTROL) = what | 1 << 15 | PHY;
	for (uint64_t t = csr_read(time); REG(MDIO_CONTROL) & 1 << 15;)
		if (csr_read(time) - t > TIMER_MS)
			return -1;
	return REG(MDIO_DATA) & 0xffff;
}
static int phy_read(unsigned reg) { return mdio(1 << 10 | reg << 5); }
static void phy_write(unsigned reg, unsigned value)
{
	REG(MDIO_DATA) = value;
	mdio(reg << 5);
}

static void mac_stop(void)
{
	REG(MAC_RX) = 0;
	REG(MAC_TX) = 0;
	REG(DMA_CONTROL) = 0;
	net.speed = 0;
}

/* four buffers back to the controller, from number i. They must not be in the cache, see dma_flush */
static void rx_give(unsigned i)
{
	for (unsigned k = i; k < i + IN_LINE; k++) {
		dma_flush(rx_data[k], BUFFER);
		rx[k].control = BUFFER | (k == RX - 1 ? RING_END : 0);
		rx[k].data = (uint64_t)rx_data[k];
		rx[k].data2 = 0;
		rx[k].status = OWN;
	}
	dma_flush(&rx[i], LINE);
}

/* there is a link: start from nothing */
static void mac_start(unsigned mbit, int full)
{
	mac_stop();
	REG(MAC_IRQ) = 0;
	REG(DMA_IRQ) = 0;
	REG(DMA_CONFIG) = 1;				/* reset */
	delay_ms(10);
	REG(DMA_CONFIG) = 0;
	delay_ms(10);
	REG(DMA_CONFIG) = 1 << 18 | 1 << 17 | 1 << 5;	/* 64 bits wide, bursts of 16 */
	REG(MAC_FILTER) = 1;				/* our address and broadcasts */
	for (int i = 0; i < 3; i++)
		REG(MAC_ADDRESS + 4 * i) = net.address[2 * i + 1] << 8 | net.address[2 * i];
	for (int i = 0; i < 4; i++)
		REG(MAC_HASH + 4 * i) = 0;
	REG(MAC_TX_FULL) = 0x1f8;
	REG(MAC_TX_START) = 1518;			/* whole frames in the FIFO */
	REG(MAC_RX_START) = 12;
	REG(MAC_FRAME_MAX) = REG(MAC_TX_MAX) = REG(MAC_RX_MAX) = FRAME + CRC;
	REG(MAC_CONTROL) = (mbit == 1000 ? 2 : mbit == 100 ? 1 : 0) | (full ? 4 : 0);

	for (unsigned i = 0; i < RX; i += IN_LINE)
		rx_give(i);
	for (unsigned i = 0; i < TX; i++)
		tx[i].status = 0;
	dma_flush(tx, sizeof(tx));
	rx_pos = tx_pos = 0;
	REG(DMA_TX_LIST) = (uint64_t)tx;
	REG(DMA_RX_LIST) = (uint64_t)rx;
	REG(DMA_TX_AUTO) = 0;
	REG(MAC_TX) = 1 << 3 | 1;			/* again after a collision */
	REG(MAC_RX) = 1 << 3 | 1;			/* whole frames */
	REG(DMA_CONTROL) = 3;
	REG(DMA_RX_POLL) = 1;
	net.speed = mbit, net.duplex = full;
}

/* from the clock interrupt: look every half second if the cable is there */
void net_tick(void)
{
	static const uint16_t speeds[] = { 10, 100, 1000, 0 };
	static unsigned count;
	unsigned mbit = 0;
	int s;

	if (!net.present || ++count % 9)
		return;
	s = phy_read(0x1a);				/* of page a43h, see net_init */
	if (s < 0)
		return;
	if (s & 4)
		mbit = speeds[s >> 4 & 3];
	if (mbit == net.speed && (!mbit || (s >> 3 & 1) == net.duplex))
		return;
	if (net.speed)
		mac_stop();
	if (mbit)
		mac_start(mbit, s >> 3 & 1);
}

static int phy_id(void) { return phy_read(2) << 16 | phy_read(3); }

void net_init(const uint8_t *mac)
{
	int id;

	for (int i = 0; i <= 15; i++)			/* the pins, U-Boot does that only when it uses the network */
		SOC(0xd401e000 + 4 * ((i < 15 ? i : 45) + 1)) = 2 << 11 | 1 << 6 | 1;
	CTRL = (CTRL & ~(1u << 8 | 1u << 3 | 1u << 1)) | 1 << 13 | 1 << 2 | 1;	/* RGMII, the clock is from the PHY */
	delay_us(10);
	CTRL |= 1 << 1;					/* out of reset */
	DELAY = 1 << 16 | 1;				/* 0: the PHY does it */
	delay_us(10);
	id = phy_id();
	if (id != 0x001cc916) {
		gpio_out(110, 0);			/* reset it */
		delay_ms(10);
		gpio_out(110, 1);
		delay_ms(100);
		id = phy_id();
	}
	if (id != 0x001cc916) {
		kprintf("Network: no RTL8211F PHY (id %x)\n", id);
		return;
	}
	if (!mac || (mac[0] & 1) || !(mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5])) {
		kprintf("Network: U-Boot gave no address\n");
		return;
	}
	memcpy(net.address, mac, 6);
	phy_write(0x1f, 0xd08);				/* 2 ns delay of the clock, both ways */
	phy_write(0x11, phy_read(0x11) | 1 << 8);
	phy_write(0x15, phy_read(0x15) | 1 << 3);
	phy_write(0x1f, 0xa43);
	if (phy_read(0) & 1 << 11 || !(phy_read(0) & 1 << 12))	/* asleep, or not negotiating */
		phy_write(0, 1 << 12 | 1 << 9);
	net.present = 1;
	kprintf("Network: RTL8211F\n");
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
	static unsigned last;
	struct descriptor *d = &tx[tx_pos];

	if (!net.speed || size < 14 || size > FRAME)
		return -1;
	for (uint64_t t = csr_read(time);;) {		/* the frame before this one: 12 us at 1 Gbit/s */
		dma_flush(&tx[last], sizeof(*d));
		if (!(tx[last].status & OWN))
			break;
		if (csr_read(time) - t > 5 * TIMER_MS)
			return -1;
	}
	memcpy(tx_data, data, size);
	dma_flush(tx_data, size);
	d->control = TX_WHOLE | size | (tx_pos == TX - 1 ? RING_END : 0);
	d->data = (uint64_t)tx_data;
	d->data2 = 0;
	asm volatile("fence rw, rw");
	d->status = OWN;
	dma_flush(d, sizeof(*d));
	REG(DMA_TX_POLL) = 1;
	last = tx_pos;
	tx_pos = (tx_pos + 1) % TX;
	return 0;
}

unsigned net_receive(void *data, unsigned max)
{
	unsigned size = 0;

	for (unsigned n = 0; net.speed && !size && n < RX; n++) {
		uint32_t status;

		dma_flush(&rx[rx_pos], sizeof(rx[0]));
		status = rx[rx_pos].status;
		if (status & OWN)
			break;
		if ((status & (RX_WHOLE | RX_ERRORS)) == RX_WHOLE) {
			size = (status & 0x3fff) - CRC;
			if (size > FRAME || (data && size > max)) {
				size = 0;
			} else if (data) {
				dma_flush(rx_data[rx_pos], size);
				memcpy(data, rx_data[rx_pos], size);
			}
		}
		if (++rx_pos % IN_LINE == 0) {
			rx_give(rx_pos - IN_LINE);
			REG(DMA_RX_POLL) = 1;
			rx_pos %= RX;
		}
	}
	return size;
}
