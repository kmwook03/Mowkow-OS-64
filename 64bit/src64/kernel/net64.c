/* The network: lwIP, one Ethernet device and loopback.
 *
 * Every lwIP call, from system calls and from the tick, runs under irq-save. The
 * device is polled by the tick instead of interrupting.
 * NOTE: up to 10 ms of latency each way; route its IRQ here if that matters.
 */
#include <arch/platform64.h>
#include <memory64.h>
#include <net64.h>
#include <unix_wait64.h>

#include "lwip/dhcp.h"
#include "lwip/etharp.h"
#include "lwip/init.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/sys.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"

/* Bounds the time one tick spends with IRQs off. */
#define FRAMES_PER_TICK64 128

uint8_t *net64_heap;
static const struct NET_DEVICE64 *device64;
static struct netif ethernet64;
static int ready64;

uint32_t net64_random(void)
{
	static uint64_t state;
	uint64_t value;

	state += platform_counter64() | 1;
	value = (state ^ state >> 30) * 0xbf58476d1ce4e5b9ULL;
	value = (value ^ value >> 27) * 0x94d049bb133111ebULL;
	return (uint32_t) (value >> 32);
}

u32_t sys_now(void)
{
	return (u32_t) (unix_ticks64() * 10);
}

/* TCP repeats what found no buffer here. */
static err_t transmit64(struct netif *netif, struct pbuf *packet)
{
	uint8_t *buffer;

	(void) netif;
	if (packet->tot_len > NET64_FRAME_MAX) { return ERR_BUF; }
	buffer = device64->transmit_buffer();
	if (buffer == NULL) { return ERR_MEM; }
	(void) pbuf_copy_partial(packet, buffer, packet->tot_len, 0);
	device64->transmit(packet->tot_len);
	return ERR_OK;
}

static err_t attach64(struct netif *netif)
{
	netif->name[0] = 'e';
	netif->name[1] = 'n';
	netif->mtu = 1500;
	netif->hwaddr_len = sizeof(device64->mac);
	for (size_t i = 0; i < sizeof(device64->mac); i++) { netif->hwaddr[i] = device64->mac[i]; }
	netif->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP | NETIF_FLAG_ETHERNET |
		NETIF_FLAG_LINK_UP;
	netif->output = etharp_output;
	netif->linkoutput = transmit64;
	return ERR_OK;
}

/* A frame that finds no memory is lost, as on the wire. */
static void receive64(void)
{
	const uint8_t *frame;
	size_t size;

	for (int i = 0; i < FRAMES_PER_TICK64 && (size = device64->receive(&frame)) != 0; i++) {
		struct pbuf *packet = pbuf_alloc(PBUF_RAW, (u16_t) size, PBUF_POOL);

		if (packet != NULL) { (void) pbuf_take(packet, frame, (u16_t) size); }
		device64->release();
		if (packet != NULL && ethernet64.input(packet, &ethernet64) != ERR_OK) {
			pbuf_free(packet);
		}
	}
}

void net64_settle(void)
{
	netif_poll_all();
}

void net64_tick(void)
{
	uint64_t irq;

	if (!ready64) { return; }
	irq = platform_irq_save64();
	if (device64 != NULL) { receive64(); }
	sys_check_timeouts();
	net64_settle();
	platform_irq_restore64(irq);
}

int net64_init(const struct NET_DEVICE64 *device)
{
	/* lwIP puts a header before and after what it was promised. */
	net64_heap = (uint8_t *) memman64_alloc_4k(&memman64, MEM_SIZE + MEMMAN64_PAGE_SIZE);
	if (net64_heap == NULL) { return -12; }
	lwip_init();
	if (device == NULL) {
		ready64 = 1;
		return 0;
	}
	device64 = device;
	if (netif_add_noaddr(&ethernet64, NULL, attach64, ethernet_input) == NULL) {
		device64 = NULL;
		ready64 = 1;
		return -5;
	}
	netif_set_default(&ethernet64);
	netif_set_up(&ethernet64);
	/* The tick may take over from here; until now it kept out. */
	int status = dhcp_start(&ethernet64) == ERR_OK ? 0 : -12;

	ready64 = 1;
	return status;
}
