/* Model MMIO and guest physical memory, including both queues per device. */
#include <arch/virtio64.h>
#include <arch/virtio_input64.h>
#include <assert.h>
#include <string.h>
#include "../src64/arch/aarch64/platform_io64.h"
#include "poll_test64.h"

#define SLOT64 0xa000000U
enum SLOT_INDEX64 { MALFORMED64, TABLET64, MOUSE64, SMALL64, KEYBOARD64, DUPLICATE64 };
static struct SLOT_MODEL64 {
	uint32_t regs[128], ready[2], queue[2], posts;
	uint8_t type;
	int stuck;
} slots64[32];
static uintptr_t pointers64[64];
static unsigned int ticks64, losses64, reports64, full64;

static unsigned int offset64(uintptr_t address)
{
	uintptr_t offset = arch64_virt_to_phys(address) - SLOT64;

	assert(offset < 32 * 512);
	return offset;
}

uint8_t a64_read8_64(uintptr_t address)
{
	unsigned int slot = offset64(address) / 512, reg = offset64(address) % 512;
	int mouse = slot == MOUSE64 || slot == TABLET64;

	if (reg == 0x102) {
		if (slot == MALFORMED64) { return 129; }
		return slots64[slot].type == 1 ? (mouse ? 35 : 4) : (slot == MOUSE64);
	}
	if (slots64[slot].type == 1) {
		if (mouse && reg == 0x12a) { return 1; }
		assert(reg == 0x10b);
		return mouse ? 0 : 0x50;
	}
	assert(slot == MOUSE64 && reg == 0x108);
	return 3;
}

void a64_write8_64(uintptr_t address, uint8_t value)
{
	unsigned int slot = offset64(address) / 512, reg = offset64(address) % 512;

	if (reg == 0x100) { assert(value == 0x11); }
	else {
		assert(reg == 0x101 && (value == 1 || value == 2));
		slots64[slot].type = value;
	}
}

uint32_t a64_read32_64(uintptr_t address)
{
	unsigned int slot = offset64(address) / 512, reg = offset64(address) % 512;
	struct SLOT_MODEL64 *s = &slots64[slot];

	switch (reg) {
	case 0: return 0x74726976;
	case 4: return 2;
	case 8: return slot <= DUPLICATE64 ? 18 : 0;
	case 0x10: return s->regs[0x14 / 4];
	case 0x34: return slot == SMALL64 ? 2 : 8;
	case 0x44: return s->ready[s->regs[0x30 / 4]];
	default: return s->regs[reg / 4];
	}
}

void a64_write32_64(uintptr_t address, uint32_t value)
{
	unsigned int slot = offset64(address) / 512, reg = offset64(address) % 512;
	struct SLOT_MODEL64 *s = &slots64[slot];
	unsigned int queue = s->regs[0x30 / 4];

	assert(queue < 2);
	if (reg == 0x44) { s->ready[queue] = value; }
	if (reg == 0x80) { s->queue[queue] = value; }
	if (reg == 0x50) {
		assert(!value && s->ready[0] && s->ready[1] && s->regs[0x70 / 4] == 15);
		s->posts++;
	}
	if (reg == 0x70 && !value && s->stuck) { return; }
	s->regs[reg / 4] = value;
}

uint64_t a64_counter64(void) { return ticks64++; }
uint64_t a64_frequency64(void) { return 10; }
void a64_relax64(void) {}
void a64_barrier64(void) {}

uintptr_t a64_physical64(uintptr_t address)
{
	size_t i = 0;

	while (i < 64 && pointers64[i] && pointers64[i] != address) { i++; }
	assert(i < 64);
	pointers64[i] = address;
	return VIRT_RAM_BASE64 + i * 8192;
}

static void *dma64(uint64_t pa)
{
	uint64_t index = (pa - VIRT_RAM_BASE64) / 8192;

	assert(index < 64 && pointers64[index]);
	return (void *) pointers64[index];
}

void arch64_dbg_puts(const char *s)
{
	if (strstr(s, "exhausted")) { full64++; }
}

void virtio_input_lost64(struct VIRTIO_INPUT_STATE64 *state)
{
	assert(!state->mouse);
	losses64++;
}

void virtio_input_event64(struct VIRTIO_INPUT_STATE64 *state, struct VIRTIO_INPUT_EVENT64 e)
{
	assert(e.type == (state->mouse ? 2 : 1));
	assert(e.value == 1 && e.code == reports64);
	reports64++;
}

static void deliver64(int slot, uint16_t code, unsigned int length)
{
	struct VIRTIO_QUEUE64 *q = dma64(slots64[slot].queue[0]);
	unsigned int n = q->used.index % 8;
	uint16_t id = q->avail.ring[n];
	struct VIRTIO_DESC64 d = q->desc[id];
	uint16_t event[4] = { slot == MOUSE64 ? 2 : 1, code, 1, 0 };

	assert(q->used.index != q->avail.index && d.flags == 2 && d.length == 8);
	memcpy(dma64(d.address), event, 8);
	q->used.ring[n] = (struct VIRTIO_USED64) { id, length };
	q->used.index++;
}

int main(void)
{
	struct VIRT_BOARD64 board = { 0 };

	for (int i = 0; i < 32; i++) { board.slots[i].start = SLOT64 + 512 * i; }
	virtio_input_init64(&board);
	assert(poll_failures64 == 4 && !virtio_input_poll64());
	assert(slots64[KEYBOARD64].posts == 8 && slots64[MOUSE64].posts == 8);
	assert(!slots64[SMALL64].posts && !slots64[DUPLICATE64].posts);
	for (int i = 0; i < 8; i++) { deliver64(KEYBOARD64, i, 8); }
	deliver64(MOUSE64, 8, 8);
	assert(virtio_input_poll64() && full64 == 1 && reports64 == 9);
	assert(slots64[KEYBOARD64].posts == 16 && slots64[MOUSE64].posts == 9);
	assert(!virtio_input_poll64());
	slots64[KEYBOARD64].stuck = 1;
	deliver64(KEYBOARD64, 9, 7);
	deliver64(MOUSE64, 9, 8);
	assert(!virtio_input_poll64() && losses64 == 1 && reports64 == 10);
	assert(poll_failures64 == 6 && !strcmp(poll_last64.stage, "reset"));
	deliver64(MOUSE64, 10, 8);
	assert(!virtio_input_poll64() && reports64 == 11 && poll_failures64 == 6);
	assert(slots64[KEYBOARD64].posts == 16 && slots64[MOUSE64].posts == 11);
	return 0;
}
