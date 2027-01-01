#include <arch/aarch64_poll64.h>
#include <arch/virtio64.h>
#include <arch/virtio_input64.h>
#include "../platform_io64.h"

#define INPUT_ID64 18U
#define INPUT_CONFIG64 0x100U
#define CFG_EV_BITS64 0x11U

/* Each role owns permanent DMA storage. A failed reset keeps it reserved. */
struct INPUT_DEVICE64 {
	uintptr_t base;
	int online;
	struct VIRTIO_INPUT_STATE64 state;
	struct VIRTIO_QUEUE64 events, status;
	struct VIRTIO_INPUT_EVENT64 buffers[VIRTIO_LIMIT64];
};

static struct INPUT_DEVICE64 keyboard64, mouse64;

static int capability64(uintptr_t base, uint8_t type, unsigned int code)
{
	uintptr_t config = base + INPUT_CONFIG64;
	uint8_t bytes;

	a64_write8_64(config, CFG_EV_BITS64);
	a64_write8_64(config + 1, type);
	bytes = a64_read8_64(config + 2);
	if (bytes > 128) { return -5; }
	if (code / 8 >= bytes) { return 0; }
	return (a64_read8_64(config + 8 + code / 8) >> (code % 8)) & 1;
}

static struct INPUT_DEVICE64 *identify64(uintptr_t base)
{
	int letter = capability64(base, EV_KEY64, 30);
	int enter = capability64(base, EV_KEY64, 28);
	int button = capability64(base, EV_KEY64, BTN_LEFT64);
	int x = capability64(base, EV_REL64, 0);
	int y = capability64(base, EV_REL64, 1);

	if (letter < 0 || enter < 0 || button < 0 || x < 0 || y < 0) { return NULL; }
	if (letter && enter && !button) { return &keyboard64; }
	if (button && x && y && !letter) { return &mouse64; }
	return NULL;
}

static int post64(struct INPUT_DEVICE64 *dev, uint16_t id)
{
	struct VIRTIO_BUFFER64 buffer = { &dev->buffers[id], sizeof(dev->buffers[id]), 1 };

	return virtio_post64(&dev->events, id, &buffer, 1, buffer.length);
}

static int start64(struct INPUT_DEVICE64 *dev, uintptr_t base)
{
	int error;

	dev->base = base;
	dev->state.mouse = dev == &mouse64;
	error = virtio_queue_init64(base, &dev->events, 0, 4);
	/* No output reports (LEDs), but the device also exposes statusq. */
	if (!error) { error = virtio_queue_init64(base, &dev->status, 1, 1); }
	if (!error) { error = virtio_ready64(base); }
	for (uint16_t i = 0; !error && i < dev->events.size; i++) { error = post64(dev, i); }
	dev->online = !error;
	return error;
}

static void fail64(uintptr_t base, struct INPUT_DEVICE64 *dev, const char *stage, int error)
{
	uintptr_t reg = base + VIRTIO_STATUS64;

	aarch64_poll_fail64("virtio-input", stage, "Status", reg, a64_read32_64(reg), error);
	if (dev && dev->online) {
		dev->online = 0;
		virtio_input_lost64(&dev->state);
	}
	if (!virtio_reset64(base) && dev) { dev->base = 0; }
}

void virtio_input_init64(const struct VIRT_BOARD64 *board)
{
	for (unsigned int i = 0; i < VIRT_SLOTS64; i++) {
		uintptr_t base = virtio_find64(board, INPUT_ID64, i);
		struct INPUT_DEVICE64 *dev;
		int error;

		if (!base) { break; }
		error = virtio_begin64(base, 0, 0);
		if (error) {
			fail64(base, NULL, "features", error);
			continue;
		}
		dev = identify64(base);
		if (!dev || dev->base) {
			fail64(base, NULL, "capabilities", dev ? -16 : -95);
			continue;
		}
		error = start64(dev, base);
		if (error) { fail64(base, dev, "queues", error); }
	}
	arch64_dbg_puts(keyboard64.online ? "virt: keyboard ready\n" : "virt: no keyboard\n");
	arch64_dbg_puts(mouse64.online ? "virt: mouse ready\n" : "virt: no mouse\n");
}

static int poll64(struct INPUT_DEVICE64 *dev)
{
	struct VIRTIO_QUEUE64 *q = &dev->events;
	uint16_t heads[VIRTIO_LIMIT64], count = 0;
	struct VIRTIO_INPUT_EVENT64 reports[VIRTIO_LIMIT64];
	int error;

	if (!dev->online) { return 0; }
	/* Retire a bounded batch before reusing heads. Duplicate completions
	 * in the same batch must not look like freshly submitted reports.
	 */
	while (count < q->size) {
		struct VIRTIO_USED64 used;

		error = virtio_take64(q, &used);
		if (error == -11) { break; }
		if (error) {
			fail64(dev->base, dev, "event queue", error);
			return 0;
		}
		heads[count++] = used.id;
	}
	if (count == q->size) { arch64_dbg_puts("virtio-input: event queue exhausted\n"); }
	for (uint16_t i = 0; i < count; i++) {
		reports[i] = dev->buffers[heads[i]];
		error = post64(dev, heads[i]);
		if (error) {
			fail64(dev->base, dev, "refill", error);
			return 0;
		}
	}
	/* TTY rendering can be slow. Refill the queue before dispatch. */
	for (uint16_t i = 0; i < count; i++) { virtio_input_event64(&dev->state, reports[i]); }
	return count == q->size;
}

int virtio_input_poll64(void)
{
	int busy = poll64(&keyboard64);

	return poll64(&mouse64) || busy;
}
