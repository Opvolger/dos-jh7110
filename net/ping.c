// SPDX-License-Identifier: GPL-2.0-or-later
/* PING.EXE [-n count] [-l size] name: does another computer answer? */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dosnet.h"
#include "lwip/icmp.h"
#include "lwip/inet_chksum.h"
#include "lwip/prot/ip4.h"
#include "lwip/raw.h"

#define ID 0xd05
static int size = 32, sequence, received;
static ip_addr_t target;
static uint64_t sent_at, total;

static uint8_t receive(void *arg, struct raw_pcb *pcb, struct pbuf *p, const ip_addr_t *from)
{
	struct icmp_echo_hdr h;
	unsigned time = net_microseconds() - sent_at, head, ttl;

	(void)arg, (void)pcb;
	head = (pbuf_get_at(p, 0) & 15) * 4;
	ttl = pbuf_get_at(p, 8);
	if (pbuf_copy_partial(p, &h, sizeof(h), head) != sizeof(h) || h.type != ICMP_ER
	    || h.id != lwip_htons(ID) || h.seqno != lwip_htons(sequence) || !ip_addr_cmp(from, &target))
		return 0;
	for (int i = 0; i < size; i++)
		if (pbuf_get_at(p, head + sizeof(h) + i) != (uint8_t)('a' + i % 23)) {
			printf("Wrong data in the answer from %s\n", ipaddr_ntoa(from));
			break;
		}
	received = sequence, total += time;
	printf("Answer from %s: bytes=%d time=%u.%03u ms TTL=%u\n", ipaddr_ntoa(from),
		(int)(p->tot_len - head - sizeof(h)), time / 1000, time % 1000, ttl);
	pbuf_free(p);
	return 1;
}

int main(int argc, char **argv)
{
	const char *error;
	int count = 4, good = 0;
	char *name = NULL;
	struct raw_pcb *pcb;

	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-n") && i + 1 < argc)
			count = atoi(argv[++i]);
		else if (!strcmp(argv[i], "-l") && i + 1 < argc)
			size = atoi(argv[++i]);
		else
			name = argv[i];
	}
	if (!name || size < 0 || size > 1472)
		return printf("PING [-n count] [-l size (0-1472)] name\n"), 1;
	error = net_start(0, 15);
	if (error)
		return printf("%s\n", error), 1;
	if (net_lookup(name, &target))
		return printf("Unknown name: %s\n", name), 1;
	printf("Pinging %s [%s] with %d bytes:\n", name, ipaddr_ntoa(&target), size);
	pcb = raw_new(IP_PROTO_ICMP);
	raw_recv(pcb, receive, NULL);
	raw_bind(pcb, IP_ADDR_ANY);
	for (sequence = 1; sequence <= count; sequence++) {
		struct pbuf *p = pbuf_alloc(PBUF_IP, sizeof(struct icmp_echo_hdr) + size, PBUF_RAM);
		struct icmp_echo_hdr *h = p->payload;

		*h = (struct icmp_echo_hdr){ ICMP_ECHO, 0, 0, lwip_htons(ID), lwip_htons(sequence) };
		for (int i = 0; i < size; i++)
			((uint8_t *)(h + 1))[i] = 'a' + i % 23;
		h->chksum = inet_chksum(h, p->len);
		sent_at = net_microseconds();
		raw_sendto(pcb, p, &target);
		pbuf_free(p);
		while (net_microseconds() - sent_at < (sequence < count || received < sequence ? 1000000 : 0))
			net_poll();
		if (received == sequence)
			good++;
		else
			printf("No answer.\n");
	}
	printf("%d sent, %d received", count, good);
	if (good)
		printf(", average %d.%03d ms", (int)(total / good / 1000), (int)(total / good % 1000));
	printf("\n");
	return good ? 0 : 1;
}
