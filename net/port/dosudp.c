/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <string.h>
#include "dosnet.h"
#include "dosudp.h"
#include "lwip/udp.h"

enum { SOCKETS = 20, WAITING = 64 };		/* packets per socket; more are lost, as on every network */

struct net_udp_socket {
	struct udp_pcb *pcb;
	struct { struct pbuf *p; ip_addr_t from; uint16_t port; } queue[WAITING];
	unsigned in, out;
};
static struct net_udp_socket sockets[SOCKETS];

int net_udp_driver(void) { return net_driver(); }

const char *net_udp_start(unsigned seconds)
{
	static int ready;
	const char *error;

	if (ready)
		return NULL;
	error = net_start(0, seconds);
	ready = !error;
	return error;
}

static void received(void *arg, struct udp_pcb *pcb, struct pbuf *p, const ip_addr_t *from, uint16_t port)
{
	struct net_udp_socket *s = arg;

	(void)pcb;
	if (s->in - s->out == WAITING) {
		pbuf_free(p);
		return;
	}
	s->queue[s->in % WAITING].p = p;
	s->queue[s->in % WAITING].from = *from;
	s->queue[s->in % WAITING].port = port;
	s->in++;
}

struct net_udp_socket *net_udp_open(unsigned port)
{
	struct net_udp_socket *s = sockets;

	while (s < sockets + SOCKETS && s->pcb)
		s++;
	if (s == sockets + SOCKETS || !(s->pcb = udp_new()))
		return NULL;
	ip_set_option(s->pcb, SOF_BROADCAST);
	if (udp_bind(s->pcb, IP_ADDR_ANY, port) != ERR_OK) {
		udp_remove(s->pcb);
		s->pcb = NULL;
		return NULL;
	}
	s->in = s->out = 0;
	udp_recv(s->pcb, received, s);
	return s;
}

void net_udp_close(struct net_udp_socket *s)
{
	for (; s->out != s->in; s->out++)
		pbuf_free(s->queue[s->out % WAITING].p);
	udp_remove(s->pcb);
	s->pcb = NULL;
}

unsigned net_udp_port(const struct net_udp_socket *s) { return s->pcb->local_port; }

int net_udp_waiting(struct net_udp_socket *s)
{
	net_poll();
	return s->in != s->out;
}

int net_udp_receive(struct net_udp_socket *s, void *data, unsigned max, uint8_t *address, unsigned *port)
{
	unsigned i = s->out % WAITING;
	int size;

	if (!net_udp_waiting(s))
		return -1;
	size = pbuf_copy_partial(s->queue[i].p, data, max, 0);
	memcpy(address, &s->queue[i].from, 4);
	*port = s->queue[i].port;
	pbuf_free(s->queue[i].p);
	s->out++;
	return size;
}

int net_udp_send(struct net_udp_socket *s, const void *data, unsigned size, const uint8_t *address, unsigned port)
{
	struct pbuf *p = size > 0xffff ? NULL : pbuf_alloc(PBUF_TRANSPORT, size, PBUF_RAM);
	ip_addr_t to;
	err_t e;

	if (!p)
		return -1;
	pbuf_take(p, data, size);
	memcpy(&to, address, 4);
	e = udp_sendto(s->pcb, p, &to, port);
	pbuf_free(p);
	return e == ERR_OK ? (int)size : -1;
}

void net_udp_address(uint8_t *own) { memcpy(own, netif_ip4_addr(&net_if), 4); }

void net_udp_broadcast(uint8_t *all)
{
	uint32_t a = netif_ip4_addr(&net_if)->addr | ~netif_ip4_netmask(&net_if)->addr;

	memcpy(all, &a, 4);
}

int net_udp_lookup(const char *name, uint8_t *address)
{
	ip_addr_t a;

	if (net_lookup(name, &a))
		return -1;
	memcpy(address, &a, 4);
	return 0;
}
