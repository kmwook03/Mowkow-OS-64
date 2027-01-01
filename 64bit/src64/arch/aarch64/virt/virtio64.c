/* Modern MMIO transport, split rings without indirect descriptors or EVENT_IDX. */
#include <arch/virtio64.h>
#include <arch/aarch64_memory64.h>
#include <arch/aarch64_poll64.h>
#include <kstring64.h>
#include "../platform_io64.h"

#define VERSION_1_64 (1ULL << 32)
#define FEATURES_OK64 11U /* ACKNOWLEDGE | DRIVER | FEATURES_OK */
#define DRIVER_OK64 (FEATURES_OK64 | 4U)
#define DESC_NEXT64 1U
#define DESC_WRITE64 2U

_Static_assert(sizeof(struct VIRTIO_DESC64) == 16 && sizeof(struct VIRTIO_USED64) == 8,
	"split ring layout");

uintptr_t virtio_find64(const struct VIRT_BOARD64 *board, uint32_t id, unsigned int ordinal)
{
	if (!id) { return 0; }
	for (unsigned int i = 0; i < VIRT_SLOTS64; i++) {
		uintptr_t base = arch64_phys_to_virt(board->slots[i].start);

		if (a64_read32_64(base) == 0x74726976 && a64_read32_64(base + 4) == 2 &&
			a64_read32_64(base + 8) == id && ordinal-- == 0) { return base; }
	}
	return 0;
}

int virtio_reset64(uintptr_t base)
{
	struct POLL_DEADLINE64 deadline;
	uint32_t status;

	poll_deadline_init64(&deadline, a64_counter64(), a64_frequency64(), 1, 1);
	a64_write32_64(base + VIRTIO_STATUS64, 0);
	do {
		status = a64_read32_64(base + VIRTIO_STATUS64);
		if (!status) {
			a64_barrier64();
			return 0;
		}
		a64_relax64();
	} while (!poll_deadline_expired64(&deadline, a64_counter64()));
	aarch64_poll_fail64("virtio", "reset", "Status", base + VIRTIO_STATUS64, status, -110);
	return -110;
}

int virtio_begin64(uintptr_t base, uint64_t required, uint64_t forbidden)
{
	int error = virtio_reset64(base);

	if (error) { return error; }
	a64_write32_64(base + VIRTIO_STATUS64, 1);
	a64_write32_64(base + VIRTIO_STATUS64, 3);
	required |= VERSION_1_64;
	for (unsigned int i = 0; i < 2; i++) {
		uint32_t want = (uint32_t) (required >> (32 * i));
		uint32_t offered;

		a64_write32_64(base + 0x14, i);
		offered = a64_read32_64(base + 0x10);
		if ((offered & want) != want || (offered & (forbidden >> (32 * i)))) {
			return -95;
		}
		a64_write32_64(base + 0x24, i);
		a64_write32_64(base + 0x20, want);
	}
	a64_write32_64(base + VIRTIO_STATUS64, FEATURES_OK64);
	return a64_read32_64(base + VIRTIO_STATUS64) == FEATURES_OK64 ? 0 : -95;
}

static void address64(uintptr_t reg, uintptr_t pa)
{
	a64_write32_64(reg, (uint32_t) pa);
	a64_write32_64(reg + 4, (uint32_t) (pa >> 32));
}

int virtio_queue_init64(uintptr_t base, struct VIRTIO_QUEUE64 *q,
	uint16_t number, uint16_t minimum)
{
	uintptr_t pa = a64_physical64((uintptr_t) q);
	uint32_t limit;
	uint16_t size = VIRTIO_LIMIT64;

	if (!minimum || (pa & 15) || !aarch64_ram_span64(pa, sizeof(*q))) { return -22; }
	a64_write32_64(base + 0x30, number);
	if (a64_read32_64(base + 0x44)) { return -16; }
	limit = a64_read32_64(base + 0x34);
	while (size > limit) { size /= 2; }
	if (size < minimum) { return -28; }
	memset(q, 0, sizeof(*q));
	q->base = base;
	q->number = number;
	q->size = size;
	q->avail.flags = 1; /* NO_INTERRUPT: task poller owns completion. */
	a64_write32_64(base + 0x38, size);
	address64(base + 0x80, pa);
	address64(base + 0x90, pa + offsetof(struct VIRTIO_QUEUE64, avail));
	address64(base + 0xa0, pa + offsetof(struct VIRTIO_QUEUE64, used));
	a64_barrier64();
	a64_write32_64(base + 0x44, 1);
	return a64_read32_64(base + 0x44) == 1 ? 0 : -5;
}

int virtio_ready64(uintptr_t base)
{
	a64_write32_64(base + VIRTIO_STATUS64, DRIVER_OK64);
	return a64_read32_64(base + VIRTIO_STATUS64) == DRIVER_OK64 ? 0 : -5;
}

int virtio_post64(struct VIRTIO_QUEUE64 *q, uint16_t head,
	const struct VIRTIO_BUFFER64 *buffers, uint16_t count, uint32_t minimum)
{
	uint32_t writable = 0;
	uint16_t index = q->avail.index;

	if (!count || head >= q->size || count > q->size - head) { return -22; }
	for (uint16_t i = 0; i < count; i++) {
		const struct VIRTIO_BUFFER64 *b = &buffers[i];
		uintptr_t pa = a64_physical64((uintptr_t) b->data);
		uint16_t next = i + 1 < count ? head + i + 1 : 0;

		if (q->chains[head + i].busy) { return -16; }
		if (!b->data || !aarch64_ram_span64(pa, b->length)) { return -22; }
		if (b->writable) {
			if (b->length > UINT32_MAX - writable) { return -22; }
			writable += b->length;
		} else if (writable) { return -22; }
		q->desc[head + i] = (struct VIRTIO_DESC64) {
			pa, b->length, (next ? DESC_NEXT64 : 0) | (b->writable ? DESC_WRITE64 : 0), next
		};
	}
	if (minimum > writable) { return -22; }
	for (uint16_t i = 0; i < count; i++) { q->chains[head + i].busy = 1; }
	q->chains[head].count = count;
	q->chains[head].minimum = minimum;
	q->chains[head].maximum = writable;
	q->pending++;
	q->avail.ring[index & (q->size - 1)] = head;
	a64_barrier64();
	q->avail.index = index + 1;
	a64_barrier64();
	a64_write32_64(q->base + 0x50, q->number);
	return 0;
}

int virtio_take64(struct VIRTIO_QUEUE64 *q, struct VIRTIO_USED64 *result)
{
	uint16_t delta = q->used.index - q->consumed;
	struct VIRTIO_USED64 entry;
	uint32_t id, irq;

	if (a64_read32_64(q->base + VIRTIO_STATUS64) != DRIVER_OK64) { return -5; }
	if (!delta) { return -11; }
	if (delta > q->pending) { return -5; }
	a64_barrier64();
	entry = q->used.ring[q->consumed & (q->size - 1)];
	id = entry.id;
	if (id >= q->size || !q->chains[id].count || entry.length < q->chains[id].minimum ||
		entry.length > q->chains[id].maximum) { return -5; }
	for (uint16_t i = 0; i < q->chains[id].count; i++) { q->chains[id + i].busy = 0; }
	q->chains[id].count = 0;
	q->pending--;
	q->consumed++;
	irq = a64_read32_64(q->base + 0x60) & 3;
	if (irq) { a64_write32_64(q->base + 0x64, irq); }
	*result = entry;
	return 0;
}
