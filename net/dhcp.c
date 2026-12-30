// SPDX-License-Identifier: GPL-2.0-or-later
/* DHCP.EXE: get an address for this computer and show it. Other programs do it themselves if needed */
#include <stdio.h>
#include "dosnet.h"

int main(void)
{
	const char *error;
	const uint8_t *m = net_if.hwaddr;

	error = net_start(1, 15);
	if (error)
		return printf("%s\n", error), 1;
	printf("Hardware   %02x:%02x:%02x:%02x:%02x:%02x, %u Mbit/s\n", m[0], m[1], m[2], m[3], m[4], m[5], net_speed());
	printf("Address    %s\n", ip4addr_ntoa(netif_ip4_addr(&net_if)));
	printf("Netmask    %s\n", ip4addr_ntoa(netif_ip4_netmask(&net_if)));
	printf("Gateway    %s\n", ip4addr_ntoa(netif_ip4_gw(&net_if)));
	printf("DNS server %s\n", ipaddr_ntoa(net_dns_server()));
	return 0;
}
