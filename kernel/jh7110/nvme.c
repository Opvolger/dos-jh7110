// SPDX-License-Identifier: GPL-2.0-or-later
/*
 * NVMe disk in the M.2 slot, from the NVMe specification. One command at a time, polled.
 * U-Boot has started the PCIe host and given the disk its address ("pci enum").
 */
#include "kernel.h"

const char storage_name[] = "NVMe";

#define STGCRG	((volatile uint32_t *)0x10230000)	/* clocks and resets of PCIe */
#define PCI_CFG	0x9c0100000ul				/* PCIe 1, bus 1, device 0 */
#define PAGE	4096u
#define CHUNK	(32 * PAGE)				/* the most bytes per command */

enum { CAP = 0, CC = 0x14 / 4, CSTS = 0x1c / 4, AQA = 0x24 / 4, ASQ = 0x28 / 4, ACQ = 0x30 / 4,
       DOORBELL = 0x1000 / 4 };
#define CC_EN 1u
#define CC_SHUTDOWN (1u << 14)
#define CC_SIZES (6u << 16 | 4u << 20)			/* queue entries of 64 and 16 bytes */
#define CSTS_RDY 1u
#define CSTS_FATAL 2u

struct queue {
	uint32_t sq[2][16] __attribute__((aligned(PAGE)));
	volatile uint32_t cq[2][4] __attribute__((aligned(PAGE)));
	volatile uint32_t *sq_bell, *cq_bell;
	unsigned int pos, phase;
};

static volatile uint32_t *regs;		/* NULL: no disk */
static struct queue admin, io;
static uint64_t prps[PAGE / 8] __attribute__((aligned(PAGE)));
static uint8_t bounce[CHUNK] __attribute__((aligned(PAGE)));
static uint64_t capacity;		/* sectors */
static uint32_t max_bytes = CHUNK;
static uint64_t timeout;		/* for ready and shutdown, in timer ticks */

static int wait_status(uint32_t mask, uint32_t value)
{
	for (uint64_t t = csr_read(time); csr_read(time) - t < timeout;)
		if ((regs[CSTS] & mask) == value)
			return 0;
	return -1;
}

/* give up on the disk; it must not write to memory any more */
static void dead(const char *why)
{
	kprintf("NVMe: %s, status %x; disk switched off\n", why, regs[CSTS]);
	regs[CC] = 0;
	wait_status(CSTS_RDY, 0);
	regs = NULL;
}

/* run one command, with a buffer in memory; returns the NVMe status, 0 = ok, -1 = no answer */
static int command(struct queue *q, uint32_t *cmd, void *buf, uint32_t bytes)
{
	uint64_t addr = (uint64_t)buf, next = (addr | (PAGE - 1)) + 1, end = addr + bytes;
	uint32_t *sq = q->sq[q->pos];
	volatile uint32_t *cq = q->cq[q->pos];
	uint32_t st;
	int n = 0;

	if (!regs)
		return -1;
	*(uint64_t *)&cmd[6] = addr;
	if (bytes && end > next) {
		for (uint64_t p = next; p < end; p += PAGE)
			prps[n++] = p;
		*(uint64_t *)&cmd[8] = n == 1 ? prps[0] : (uint64_t)prps;
	}
	memcpy(sq, cmd, 64);
	asm volatile("fence rw, rw");
	q->pos ^= 1;
	asm volatile("fence iorw, iorw");
	*q->sq_bell = q->pos;
	for (uint64_t t = csr_read(time); (cq[3] >> 16 & 1) != q->phase;)
		if (csr_read(time) - t > 30ul * 4000000) {
			dead("no answer");
			return -1;
		}
	asm volatile("fence iorw, iorw");
	st = cq[3] >> 17 & 0x7ff;
	if (!q->pos)
		q->phase ^= 1;
	*q->cq_bell = q->pos;
	return st;
}

static void queue_init(struct queue *q, int id, int stride)
{
	memset((void *)q->cq, 0, sizeof(q->cq));
	q->pos = 0;
	q->phase = 1;
	q->sq_bell = regs + DOORBELL + 2 * id * stride;
	q->cq_bell = q->sq_bell + stride;
}

/* start the disk; returns 0 if there is one that we can use */
int storage_init(void)
{
	volatile uint32_t *cfg = (volatile uint32_t *)PCI_CFG;
	uint32_t cmd[16], caplo, caphi;
	char model[41];
	int i, stride;

	/* without these clocks, or in reset, PCIe does not answer and the CPU hangs */
	if (!(STGCRG[11] >> 31 && STGCRG[12] >> 31 && STGCRG[13] >> 31) || STGCRG[0x74 / 4] & 0x3fu << 17) {
		kprintf("NVMe: PCIe is off (use \"pci enum\" in U-Boot)\n");
		return -1;
	}
	if (cfg[0] == ~0u || cfg[2] >> 8 != 0x010802 || (cfg[4] & ~15u) == 0) {
		kprintf("NVMe: no disk\n");
		return -1;
	}
	cfg[1] = (cfg[1] & 0xffff) | 0x406;	/* memory, bus master, no interrupt */
	regs = (volatile uint32_t *)((uint64_t)(cfg[4] & ~15u) | ((cfg[4] >> 1 & 3) == 2 ? (uint64_t)cfg[5] << 32 : 0));

	caplo = regs[CAP];
	caphi = regs[CAP + 1];
	timeout = ((caplo >> 24) + 1) * 2000000ul;	/* the field is in 0.5 s */
	stride = 1 << (caphi & 15);
	if (caphi >> 16 & 15) {			/* smallest page size of the disk */
		kprintf("NVMe: no 4 KB pages\n");
		return regs = NULL, -1;
	}
	regs[CC] = 0;
	if (wait_status(CSTS_RDY, 0))
		return dead("does not stop"), -1;
	queue_init(&admin, 0, stride);
	queue_init(&io, 1, stride);
	regs[AQA] = 1 << 16 | 1;		/* 2 entries */
	regs[ASQ] = (uint64_t)admin.sq;
	regs[ASQ + 1] = (uint64_t)admin.sq >> 32;
	regs[ACQ] = (uint64_t)admin.cq;
	regs[ACQ + 1] = (uint64_t)admin.cq >> 32;
	asm volatile("fence iorw, iorw");
	regs[CC] = CC_SIZES | CC_EN;
	if (wait_status(CSTS_RDY | CSTS_FATAL, CSTS_RDY))
		return dead("does not start"), -1;

	memset(cmd, 0, sizeof(cmd));		/* identify the controller */
	cmd[0] = 6;
	cmd[10] = 1;
	if (command(&admin, cmd, bounce, PAGE))
		return dead("identify failed"), -1;
	memcpy(model, bounce + 24, 40);
	for (i = 40; i && (model[i - 1] == ' ' || !model[i - 1]); i--)
		;
	model[i] = 0;
	if (bounce[77] && bounce[77] < 5)	/* its limit, as a power of 2 pages */
		max_bytes = PAGE << bounce[77];

	memset(cmd, 0, sizeof(cmd));		/* identify namespace 1 */
	cmd[0] = 6;
	cmd[1] = 1;
	if (command(&admin, cmd, bounce, PAGE))
		return dead("no namespace 1"), -1;
	capacity = *(uint64_t *)bounce;
	i = bounce[128 + 4 * (bounce[26] & 15) + 2];
	if (i != 9)
		return dead("sectors are not 512 bytes"), -1;

	memset(cmd, 0, sizeof(cmd));		/* completion queue 1, without interrupt */
	cmd[0] = 5;
	cmd[10] = 1 << 16 | 1;
	cmd[11] = 1;
	if (command(&admin, cmd, (void *)io.cq, 0))
		return dead("no completion queue"), -1;
	memset(cmd, 0, sizeof(cmd));		/* submission queue 1 */
	cmd[0] = 1;
	cmd[10] = 1 << 16 | 1;
	cmd[11] = 1 << 16 | 1;
	if (command(&admin, cmd, io.sq, 0))
		return dead("no submission queue"), -1;
	kprintf("NVMe: %s, %lu MB\n", model, capacity >> 11);
	return 0;
}

int storage_rw(int write, uint64_t lba, void *buf, uint32_t count)
{
	uint8_t *p = buf;
	int copy = ((uint64_t)buf & 3) != 0;	/* the disk wants an address that is a multiple of 4 */

	if (lba >= capacity || count > capacity - lba)
		return -1;
	while (count) {
		uint32_t n = count < max_bytes / 512 ? count : max_bytes / 512;
		uint32_t cmd[16] = { write ? 1 : 2, 1 };
		int st;

		if (copy && write)
			memcpy(bounce, p, 512 * n);
		cmd[10] = lba;
		cmd[11] = lba >> 32;
		cmd[12] = (n - 1) | (write ? 1u << 30 : 0);	/* FUA: not only in the disk's cache */
		st = command(&io, cmd, copy ? bounce : p, 512 * n);
		if (st) {
			kprintf("NVMe: %s of sector %lu failed (%x)\n", write ? "write" : "read", lba, st);
			return -1;
		}
		if (copy && !write)
			memcpy(p, bounce, 512 * n);
		lba += n;
		p += 512 * n;
		count -= n;
	}
	return 0;
}

/* tell the disk that the power may go off */
void storage_stop(void)
{
	if (!regs)
		return;
	regs[CC] = CC_SIZES | CC_EN | CC_SHUTDOWN;
	wait_status(3 << 2, 2 << 2);
	regs = NULL;
}
