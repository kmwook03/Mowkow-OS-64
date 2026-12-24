#ifndef MOWKOW64_NET64_H
#define MOWKOW64_NET64_H

#include <stddef.h>
#include <stdint.h>

#define NET64_FRAME_MAX 1514U

/* An Ethernet device. All of it runs under irq-save and never waits. */
struct NET_DEVICE64 {
	uint8_t mac[6];
	/* A buffer for one frame, or NULL while all are on their way; `transmit` sends
	 * the first `size` bytes of the one handed out last.
	 */
	uint8_t *(*transmit_buffer)(void);
	void (*transmit)(size_t size);
	/* The oldest received frame, or 0; it is the caller's until `release`. */
	size_t (*receive)(const uint8_t **frame);
	void (*release)(void);
};

/* Once, after memory; the tick keeps out until it is done. Without a device there is only loopback.
 * An address comes from DHCP and may take until long after this returns.
 */
int net64_init(const struct NET_DEVICE64 *device);
/* From the 100-Hz IRQ: received frames and protocol timers. */
void net64_tick(void);
/* After each batch of lwIP calls, still under irq-save: hands over what they sent
 * to this machine itself.
 */
void net64_settle(void);

/* For lwIP only. The numbers come from a cycle counter: they spread ports and
 * sequence numbers but are NOT cryptographic entropy.
 */
extern uint8_t *net64_heap;
uint32_t net64_random(void);

#endif
