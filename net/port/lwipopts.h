/* SPDX-License-Identifier: GPL-2.0-or-later */
/* lwIP inside a DOS program: IPv4, no threads, everything happens in net_poll() */
#pragma once
#define NO_SYS 1
#define SYS_LIGHTWEIGHT_PROT 0
#define LWIP_NETCONN 0
#define LWIP_SOCKET 0
#define LWIP_IPV6 0
#define LWIP_RAW 1
#define LWIP_DNS 1
#define LWIP_DHCP 1
#define LWIP_DHCP_DOES_ACD_CHECK 0
#define LWIP_NETIF_HOSTNAME 1
#define LWIP_STATS 0
#define LWIP_BROADCAST_PING 0
#define LWIP_MULTICAST_PING 0

#define MEM_ALIGNMENT 8
#define ETH_PAD_SIZE 2			/* the IP header at a multiple of 4 */
#define MEM_SIZE (512 * 1024)
#define PBUF_POOL_SIZE 256
#define MEMP_NUM_PBUF 64
#define MEMP_NUM_TCP_SEG 256
#define MEMP_NUM_UDP_PCB 24
#define ARP_QUEUEING 1			/* keep all packets that wait for an answer to ARP, not only the last */
#define MEMP_NUM_ARP_QUEUE 64

#define TCP_MSS 1460
#define LWIP_WND_SCALE 1
#define TCP_RCV_SCALE 1
#define TCP_WND (80 * TCP_MSS)		/* fits in the ring of the driver (128 frames) */
#define TCP_SND_BUF (40 * TCP_MSS)
#define TCP_SND_QUEUELEN 160
#define LWIP_TCP_SACK_OUT 1
#define HTTPC_HAVE_FILE_IO 0
