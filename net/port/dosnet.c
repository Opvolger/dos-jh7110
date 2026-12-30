/* SPDX-License-Identifier: GPL-2.0-or-later */
/* lwIP on the packet driver of the kernel (INT 60h, see docs/network.md) */
#include <conio.h>
#include <dos.h>
#include <stdio.h>
#include <string.h>
#include "dosnet.h"
#include "lwip/dhcp.h"
#include "lwip/dns.h"
#include "lwip/etharp.h"
#include "lwip/init.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"

struct netif net_if;
static uint8_t frame[1536];

/* what the driver keeps for the next program (at most 64 bytes) */
#define MAGIC 0x31504944
static struct saved { uint32_t magic, address, mask, gateway, dns; uint32_t fill; uint64_t until; } saved;

static uint64_t int60(unsigned ax, uint64_t cx, const void *si, void *di, int *error)
{
	struct dosregs r = { .ax = ax, .cx = cx, .si = (uintptr_t)si, .di = (uintptr_t)di };

	int_call(0x60, &r);
	if (error)
		*error = r.flags & CARRY;
	return ax >> 8 == 0xf0 ? r.ax : r.cx;
}

uint64_t net_microseconds(void)
{
	struct dosregs r = { .ax = 0xf000 };

	int_call(0x1a, &r);
	return r.ax;
}

unsigned net_speed(void)
{
	int error;
	unsigned speed = int60(0xf000, 0, 0, 0, &error);

	return error ? 0 : speed;
}

u32_t sys_now(void)
{
	return net_microseconds() / 1000;
}

unsigned net_random(void)
{
	static uint64_t x;

	if (!x)				/* different for every board and moment */
		for (int i = 0; i < 6; i++)
			x = x * 257 + net_if.hwaddr[i];
	x = (x ^ net_microseconds()) * 6364136223846793005ul + 1442695040888963407ul;
	return x >> 32;
}

static err_t output(struct netif *n, struct pbuf *p)
{
	static uint8_t out[1536];
	unsigned size = p->tot_len - ETH_PAD_SIZE;
	int error;

	(void)n;
	if (size > sizeof(out))
		return ERR_BUF;
	pbuf_copy_partial(p, out, size, ETH_PAD_SIZE);
	int60(0x0400, size, out, 0, &error);
	return error ? ERR_IF : ERR_OK;
}

static err_t init(struct netif *n)
{
	n->name[0] = 'e', n->name[1] = 't';
	n->output = etharp_output;
	n->linkoutput = output;
	n->mtu = 1500;
	n->hwaddr_len = 6;
	int60(0x0600, 6, 0, n->hwaddr, 0);
	n->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET | NETIF_FLAG_LINK_UP;
	netif_set_hostname(n, "dos");
	return ERR_OK;
}

void net_poll(void)
{
	static uint64_t last;
	uint64_t now;
	unsigned size;
	struct pbuf *p;

	for (int i = 0; i < 64 && (size = int60(0xf100, sizeof(frame), 0, frame, 0)) != 0; i++) {
		p = pbuf_alloc(PBUF_RAW, size + ETH_PAD_SIZE, PBUF_POOL);
		if (!p)
			break;		/* no memory: as if it was lost on the way */
		pbuf_take_at(p, frame, size, ETH_PAD_SIZE);
		if (net_if.input(p, &net_if) != ERR_OK)
			pbuf_free(p);
	}
	sys_check_timeouts();
	now = net_microseconds();
	if (now - last > 50000) {
		last = now;
		kbhit();		/* DOS looks for Ctrl-C */
	}
}

static int wait(uint64_t start, unsigned seconds)
{
	return net_microseconds() - start < seconds * 1000000ul;
}

int net_driver(void)
{
	int error;

	int60(0x0100, 0, 0, 0, &error);
	return !error;
}

const char *net_start(int new_address, unsigned seconds)
{
	static int added;
	uint64_t t;
	struct dhcp *d;

	if (!net_driver())
		return "There is no network driver.";
	for (t = net_microseconds(); !net_speed();) {		/* it takes some seconds after a start */
		kbhit();
		if (!wait(t, seconds))
			return "The network cable is not connected.";
	}
	int60(0xf200, 0, 0, 0, 0);
	if (!added) {				/* a second try after an error must not do this again */
		lwip_init();
		netif_add_noaddr(&net_if, NULL, init, ethernet_input);
	}
	added = 1;
	netif_set_default(&net_if);
	netif_set_up(&net_if);

	if (!new_address && int60(0xf300, sizeof(saved), 0, &saved, 0) == sizeof(saved)
	    && saved.magic == MAGIC && net_microseconds() < saved.until) {
		ip4_addr_t a = { saved.address }, m = { saved.mask }, g = { saved.gateway };
		ip_addr_t dns = { saved.dns };

		netif_set_addr(&net_if, &a, &m, &g);
		dns_setserver(0, &dns);
		return NULL;
	}
	if (dhcp_start(&net_if) != ERR_OK)
		return "DHCP does not start.";
	for (t = net_microseconds(); !dhcp_supplied_address(&net_if); net_poll())
		if (!wait(t, seconds))
			return "No answer from a DHCP server.";
	d = netif_dhcp_data(&net_if);
	saved = (struct saved){ MAGIC, netif_ip4_addr(&net_if)->addr, netif_ip4_netmask(&net_if)->addr,
		netif_ip4_gw(&net_if)->addr, dns_getserver(0)->addr, 0,
		net_microseconds() + (uint64_t)(d->offered_t0_lease / 2) * 1000000 };
	int60(0xf301, sizeof(saved), 0, &saved, 0);
	return NULL;
}

const ip_addr_t *net_dns_server(void)
{
	return dns_getserver(0);
}

static struct { int done; ip_addr_t address; } answer;

static void found(const char *name, const ip_addr_t *address, void *arg)
{
	(void)name, (void)arg;
	answer.done = address ? 1 : -1;
	if (address)
		answer.address = *address;
}

int net_lookup(const char *name, ip_addr_t *to)
{
	err_t e;

	answer.done = 0;
	e = dns_gethostbyname(name, to, found, NULL);
	if (e == ERR_OK)
		return 0;
	if (e != ERR_INPROGRESS)
		return -1;
	while (!answer.done)
		net_poll();
	*to = answer.address;
	return answer.done == 1 ? 0 : -1;
}
