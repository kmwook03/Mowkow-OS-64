/* lwIP configuration: IPv4 with ARP, ICMP, DHCP, UDP and TCP, on the raw API. All
 * of it runs with IRQs off, so it needs no locks of its own; see kernel/net64.c.
 */
#ifndef MOWKOW64_LWIPOPTS_H
#define MOWKOW64_LWIPOPTS_H

#define NO_SYS 1
#define SYS_LIGHTWEIGHT_PROT 0
#define LWIP_SOCKET 0
#define LWIP_NETCONN 0
#define LWIP_IPV6 0
#define LWIP_RAW 0
#define LWIP_DNS 0
#define LWIP_DHCP 1
#define LWIP_ACD 0
#define LWIP_DHCP_DOES_ACD_CHECK 0
/* Only how much of the heap is in use. */
#define LWIP_STATS 1
#define LINK_STATS 0
#define ETHARP_STATS 0
#define IP_STATS 0
#define IPFRAG_STATS 0
#define ICMP_STATS 0
#define UDP_STATS 0
#define TCP_STATS 0
#define MEMP_STATS 0
#define SYS_STATS 0
#define LWIP_NOASSERT 1

/* 127.0.0.1, and an interface's own address. */
#define LWIP_HAVE_LOOPIF 1
#define LWIP_NETIF_LOOPBACK 1

#define SO_REUSE 1
#define IP_SOF_BROADCAST 1
#define TCP_LISTEN_BACKLOG 1

/* What was sent and not yet acknowledged lives in the heap, which net64_init()
 * allocates; a full heap makes senders wait.
 */
#define MEM_ALIGNMENT 8
#define MEM_SIZE (1024 * 1024)
#define LWIP_RAM_HEAP_POINTER net64_heap

/* A receive window fits the 64-KiB ring of a socket, so received data leaves the
 * pool at once and a slow reader cannot starve the others.
 */
#define TCP_MSS 1460
#define TCP_WND (32 * 1024)
#define TCP_SND_BUF (32 * 1024)
#define TCP_SND_QUEUELEN 64
#define TCP_OOSEQ_MAX_PBUFS 24
#define PBUF_POOL_SIZE 128
#define MEMP_NUM_TCP_PCB 64
#define MEMP_NUM_TCP_PCB_LISTEN 32
#define MEMP_NUM_UDP_PCB 33
#define MEMP_NUM_TCP_SEG 1024

/* A whole 64-KiB datagram in fragments. */
#define IP_REASSEMBLY 1
#define IP_FRAG 1
#define IP_REASS_MAX_PBUFS 48
#define ARP_QUEUEING 1
#define MEMP_NUM_ARP_QUEUE 64
#define MEMP_NUM_FRAG_PBUF 64
#define MEMP_NUM_PBUF 64

#define LWIP_RAND() net64_random()
#define LWIP_HOOK_TCP_ISN(local, local_port, remote, remote_port) \
	((void) (local), (void) (remote), net64_random())

#endif
