/* SPDX-License-Identifier: GPL-2.0-or-later */
/* UDP for games, without the headers of lwIP. Addresses are 4 bytes in network order, ports are normal
 * numbers. Nothing here waits, except net_udp_start() and net_udp_lookup(). */
#pragma once
#include <stdint.h>

struct net_udp_socket;

int net_udp_driver(void);				/* is there a network driver? */
/* returns NULL if there is a network, or the reason why not; may take this many seconds the first time.
 * 0: only if the cable is in and the address is known already */
const char *net_udp_start(unsigned seconds);
struct net_udp_socket *net_udp_open(unsigned port);		/* 0: any free port. NULL if the port is in use */
void net_udp_close(struct net_udp_socket *s);
unsigned net_udp_port(const struct net_udp_socket *s);
/* next packet: its size (cut off at max), or -1 if there is none */
int net_udp_receive(struct net_udp_socket *s, void *data, unsigned max, uint8_t *address, unsigned *port);
int net_udp_waiting(struct net_udp_socket *s);			/* is there a packet? */
int net_udp_send(struct net_udp_socket *s, const void *data, unsigned size, const uint8_t *address, unsigned port);
void net_udp_address(uint8_t *own);
void net_udp_broadcast(uint8_t *all);			/* everyone on this network */
int net_udp_lookup(const char *name, uint8_t *address);	/* 0 if found */
