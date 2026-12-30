/* SPDX-License-Identifier: GPL-2.0-or-later */
/* lwIP on the packet driver of DOS for RISC-V. After net_start() use the raw API of lwIP (udp_new,
 * tcp_new, raw_new); its callbacks come from net_poll(), so call that often. */
#pragma once
#include "lwip/ip_addr.h"
#include "lwip/netif.h"

extern struct netif net_if;

/* Wait for the cable and get an address: the one of an earlier program, or with DHCP (always if
 * new_address is set). Returns 0, or -1 after it told the user what is wrong. */
int net_start(int new_address);
void net_poll(void);				/* handle received frames and timers; checks Ctrl-C */
int net_lookup(const char *name, ip_addr_t *to);	/* name or number to address, 0 if found */
const ip_addr_t *net_dns_server(void);
unsigned net_speed(void);			/* Mbit/s, 0: no cable */
uint64_t net_microseconds(void);
