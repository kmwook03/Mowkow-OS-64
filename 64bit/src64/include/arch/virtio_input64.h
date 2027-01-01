#ifndef MOWKOW64_ARCH_VIRTIO_INPUT64_H
#define MOWKOW64_ARCH_VIRTIO_INPUT64_H

#include <stdint.h>

#define EV_SYN64 0U
#define EV_KEY64 1U
#define EV_REL64 2U
#define BTN_LEFT64 0x110U

struct VIRTIO_INPUT_EVENT64 {
	uint16_t type, code;
	int32_t value;
};

struct VIRTIO_INPUT_STATE64 {
	int mouse, dropping;
	int32_t dx, dy, buttons;
};

/* Single desktop task, after GUI startup. A lost report cancels held
 * modifiers or a drag and discards the partial frame through SYN_REPORT.
 */
void virtio_input_lost64(struct VIRTIO_INPUT_STATE64 *state);
void virtio_input_event64(struct VIRTIO_INPUT_STATE64 *state, struct VIRTIO_INPUT_EVENT64 event);

#endif
