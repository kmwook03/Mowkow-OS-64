#ifndef MOWKOW64_ARCH_VIRTIO64_H
#define MOWKOW64_ARCH_VIRTIO64_H

#include <arch/aarch64_virt64.h>

#define VIRTIO_LIMIT64 64U
#define VIRTIO_STATUS64 0x70U

struct VIRTIO_DESC64 {
	uint64_t address;
	uint32_t length;
	uint16_t flags, next;
};

struct VIRTIO_USED64 {
	uint32_t id, length;
};

struct VIRTIO_BUFFER64 {
	void *data;
	uint32_t length;
	int writable;
};

struct VIRTIO_QUEUE64 {
	_Alignas(16) struct VIRTIO_DESC64 desc[VIRTIO_LIMIT64];
	struct {
		uint16_t flags, index, ring[VIRTIO_LIMIT64];
	} avail;
	volatile struct {
		uint16_t flags, index;
		struct VIRTIO_USED64 ring[VIRTIO_LIMIT64];
	} used;

	uintptr_t base;
	uint16_t number, size, consumed, pending;
	/* Drivers choose contiguous descriptor ranges. Only heads have a count. */
	struct {
		uint16_t busy, count;
		uint32_t minimum, maximum;
	} chains[VIRTIO_LIMIT64];
};

/* Boot/task context, one serialized owner per coherent MMIO device. After
 * begin, configure all queues before ready. On failure, reset before reusing
 * any queue or payload storage. Keep DMA memory pinned if reset fails.
 */
uintptr_t virtio_find64(const struct VIRT_BOARD64 *board, uint32_t id, unsigned int ordinal);
int virtio_reset64(uintptr_t base);
int virtio_begin64(uintptr_t base, uint64_t required, uint64_t forbidden);
int virtio_queue_init64(uintptr_t base, struct VIRTIO_QUEUE64 *q,
	uint16_t number, uint16_t minimum);
int virtio_ready64(uintptr_t base);
int virtio_post64(struct VIRTIO_QUEUE64 *q, uint16_t head,
	const struct VIRTIO_BUFFER64 *buffers, uint16_t count, uint32_t minimum);
/* -EAGAIN if empty. Protocol errors require reset, even if no head was returned. */
int virtio_take64(struct VIRTIO_QUEUE64 *q, struct VIRTIO_USED64 *result);

#endif
