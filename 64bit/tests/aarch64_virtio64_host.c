#include <assert.h>
#include <block64.h>
#include <string.h>
#include <stdlib.h>
#include <arch/virtio64.h>
#include "../src64/arch/aarch64/platform_io64.h"
#include "poll_test64.h"

#define SLOT64 0xa000000U
static uint32_t regs64[32][128], offered64[2], accepted64[2];
static unsigned int ticks64, barriers64, notify64;
static int stuck64, reject64;
static uintptr_t base64;
static struct VIRT_BOARD64 board64;

static uintptr_t pointers64[16];
static int emulate64;
enum FAULT64 { OK64, IOERR64, BAD_ID64, SHORT64, TIMEOUT64 };
static enum FAULT64 fault64;
static uint8_t disk64[12 * 512];

static void *dma64(uint64_t pa)
{
	uintptr_t index = (pa - VIRT_RAM_BASE64) / 8192;

	assert(index < 16 && pointers64[index]);
	return (void *) pointers64[index];
}

static void complete64(void)
{
	struct VIRTIO_QUEUE64 *q = dma64(regs64[7][0x80 / 4]);
	struct VIRTIO_DESC64 *d = q->desc;
	uint32_t type;
	uint64_t sector;
	uint32_t length = 1;
	uint8_t *header = dma64(d[0].address);
	uint8_t *status;

	assert(q->avail.index == (uint16_t) (q->used.index + 1));
	assert(d[0].length == 16 && d[0].flags == 1 && d[0].next == 1);
	memcpy(&type, header, 4);
	memcpy(&sector, header + 8, 8);
	if (fault64 == TIMEOUT64) { return; }
	if (type == 4) {
		assert(!sector);
		d++;
	} else {
		void *data = dma64(d[1].address);

		assert(sector < 12 && d[1].length <= (12 - sector) * 512);
		assert(d[1].next == 2 && d[1].length <= 4096);
		if (!type) {
			assert(d[1].flags == 3);
			memcpy(data, disk64 + sector * 512, d[1].length);
			if (fault64 != SHORT64) { length += d[1].length; }
		} else {
			assert(type == 1 && d[1].flags == 1);
			if (!fault64) { memcpy(disk64 + sector * 512, data, d[1].length); }
		}
		d += 2;
	}
	assert(d->flags == 2 && d->length == 1);
	status = dma64(d->address);
	assert(*status == 0xff);
	*status = fault64 == IOERR64;
	q->used.ring[q->used.index % q->size] = (struct VIRTIO_USED64) {
		fault64 == BAD_ID64, length
	};
	q->used.index++;
}

uint32_t a64_read32_64(uintptr_t address)
{
	uintptr_t offset = arch64_virt_to_phys(address) - SLOT64;

	assert(offset < sizeof(regs64) && !(offset & 3));
	if (address == base64 + 0x10) { return offered64[regs64[7][0x14 / 4]]; }
	return regs64[offset / 512][offset % 512 / 4];
}

void a64_write32_64(uintptr_t address, uint32_t value)
{
	uint32_t *r = regs64[7];
	uintptr_t offset = address - base64;

	assert(offset < 512 && !(offset & 3));
	if (offset == 0x70 && !value) {
		if (stuck64) { return; }
		r[0x44 / 4] = 0;
	}
	if (offset == 0x70 && value == 11 && reject64) { value = 3; }
	if (offset == 0x20) { accepted64[r[0x24 / 4]] = value; }
	if (offset == 0x50) { notify64++; if (emulate64) { complete64(); } }
	r[offset / 4] = value;
}

uint64_t a64_counter64(void) { return ticks64++; }
uint64_t a64_frequency64(void) { return 10; }
void a64_relax64(void) {}
void a64_barrier64(void) { barriers64++; }
uintptr_t a64_physical64(uintptr_t address)
{
	for (unsigned int i = 0; i < 16; i++) {
		if (!pointers64[i] || pointers64[i] == address) {
			pointers64[i] = address;
			return VIRT_RAM_BASE64 + 8192 * i;
		}
	}
	abort();
}

static void block64(void)
{
	const struct BLOCK64_OPS *ops = NULL;
	uint8_t bytes[10 * 512];

	stuck64 = 0;
	emulate64 = 1;
	offered64[0] = 0;
	assert(virtio_blk_probe64(&board64, &ops) == -95 && !ops);
	offered64[0] = 0x220;
	assert(virtio_blk_probe64(&board64, &ops) == -95 && !ops);
	offered64[0] = 512;
	assert(virtio_blk_probe64(&board64, &ops) == -5 && !ops);
	regs64[7][0x100 / 4] = 12;
	assert(!virtio_blk_probe64(&board64, &ops) && ops->sector_count() == 12);
	notify64 = 0;
	assert(ops->read(3, 10, bytes) == -22 && ops->write(UINT64_MAX, 2, bytes) == -22);
	assert(ops->write(0, 1, (void *) (UINTPTR_MAX - 3)) == -22 && !notify64);
	for (size_t i = 0; i < sizeof(bytes); i++) { bytes[i] = (uint8_t) (i / 512 + 1); }
	assert(!ops->write(2, 10, bytes) && notify64 == 2);
	assert(!memcmp(bytes, disk64 + 1024, sizeof(bytes)) && !ops->flush());
	memset(bytes, 0, sizeof(bytes));
	fault64 = IOERR64;
	assert(ops->read(2, 1, bytes) == -5 && !bytes[0] && ops->flush() == -5);
	fault64 = OK64;
	assert(!ops->read(2, 10, bytes) && !memcmp(bytes, disk64 + 1024, sizeof(bytes)));
	bytes[0] = 42;
	for (fault64 = BAD_ID64; fault64 <= SHORT64; fault64++) {
		assert(ops->read(2, 1, bytes) == -5 && bytes[0] == 42 && !ops->sector_count());
		assert(!virtio_blk_probe64(&board64, &ops));
	}
	stuck64 = 1;
	notify64 = 0;
	assert(ops->read(2, 1, bytes) == -110 && !strcmp(poll_last64.stage, "reset"));
	assert(ops->write(0, 1, bytes) == -5 && ops->flush() == -5);
	assert(virtio_blk_probe64(&board64, &ops) == -16 && notify64 == 1);
	stuck64 = 0;
	fault64 = OK64;
	assert(!virtio_blk_probe64(&board64, &ops) && !ops->flush());
}

int main(void)
{
	static struct VIRTIO_QUEUE64 q;
	struct VIRTIO_USED64 result;
	uint32_t *r = regs64[7];
	char data[16];
	struct VIRTIO_BUFFER64 buffers[] = { { data, 8, 0 }, { data + 8, 8, 1 } };

	for (unsigned int i = 0; i < 32; i++) {
		board64.slots[i].start = SLOT64 + 512 * i;
		regs64[i][0] = 0x74726976;
		regs64[i][1] = 2;
	}
	regs64[2][1] = 1;
	regs64[2][2] = regs64[7][2] = 2;
	regs64[4][2] = regs64[11][2] = 18;
	base64 = virtio_find64(&board64, 2, 0);
	assert(base64 == arch64_phys_to_virt(SLOT64 + 7 * 512));
	assert(!virtio_find64(&board64, 2, 1) && !virtio_find64(&board64, 0, 0));
	assert(virtio_find64(&board64, 18, 1) == base64 + 4 * 512);
	offered64[0] = 0x220;
	assert(virtio_begin64(base64, 512, 0) == -95);
	offered64[1] = 3;
	assert(virtio_begin64(base64, 512, 32) == -95);
	reject64 = 1;
	assert(virtio_begin64(base64, 512, 0) == -95);
	reject64 = 0;
	assert(!virtio_begin64(base64, 512, 0));
	assert(accepted64[0] == 512 && accepted64[1] == 1);
	assert(virtio_queue_init64(base64, &q, 1, 3) == -28);
	r[0x34 / 4] = 7;
	assert(!virtio_queue_init64(base64, &q, 1, 3));
	assert(virtio_queue_init64(base64, &q, 1, 3) == -16);
	assert(q.size == 4 && r[0x38 / 4] == 4 && !virtio_ready64(base64));
	assert(r[0x80 / 4] == a64_physical64((uintptr_t) q.desc));
	assert(r[0x90 / 4] == r[0x80 / 4] + offsetof(struct VIRTIO_QUEUE64, avail));
	assert(r[0xa0 / 4] == r[0x80 / 4] + offsetof(struct VIRTIO_QUEUE64, used));
	q.avail.index = q.consumed = q.used.index = UINT16_MAX;
	assert(virtio_post64(&q, 3, buffers, 2, 8) == -22);
	assert(virtio_post64(&q, 1, buffers, 2, 9) == -22);
	barriers64 = 0;
	assert(!virtio_post64(&q, 1, buffers, 2, 8));
	assert(!q.avail.index && q.avail.ring[3] == 1 && barriers64 == 2 && notify64 == 1);
	assert(q.desc[1].flags == 1 && q.desc[1].next == 2 && q.desc[2].flags == 2);
	assert(virtio_post64(&q, 2, buffers + 1, 1, 8) == -16);
	assert(!virtio_post64(&q, 0, buffers + 1, 1, 8));
	assert(virtio_take64(&q, &result) == -11);
	q.used.index = 2;
	assert(virtio_take64(&q, &result) == -5);
	q.used.index = 1;
	for (unsigned int i = 0; i < 5; i++) {
		const struct VIRTIO_USED64 bad[] = { { UINT32_MAX, 8 }, { 2, 8 }, { 3, 8 },
			{ 1, 7 }, { 1, 9 } };

		q.used.ring[3] = bad[i];
		assert(virtio_take64(&q, &result) == -5 && q.pending == 2);
	}
	q.used.ring[3] = (struct VIRTIO_USED64) { 0, 8 };
	assert(!virtio_take64(&q, &result) && !result.id && !q.consumed);
	q.used.ring[0] = q.used.ring[3];
	assert(virtio_take64(&q, &result) == -5);
	q.used.ring[0] = (struct VIRTIO_USED64) { 1, 8 };
	assert(!virtio_take64(&q, &result) && result.id == 1 && !q.pending);
	stuck64 = 1;
	assert(virtio_reset64(base64) == -110 && poll_failures64 == 1);
	assert(!strcmp(poll_last64.stage, "reset") && poll_last64.value == 15);
	block64();
	return 0;
}
