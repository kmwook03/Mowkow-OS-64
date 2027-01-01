#include <arch/aarch64_boot64.h>
#include <arch/arch64.h>
#include <arch/virtio_input64.h>
#include <gui64.h>
#include <keyboard64.h>

#define SYN_REPORT64 0U
#define SYN_DROPPED64 3U

_Static_assert(sizeof(struct VIRTIO_INPUT_EVENT64) == 8, "virtio-input event layout");

static uint16_t scancode64(uint16_t code)
{
	/* Linux evdev numbers match set 1 through the keypad decimal key. */
	if (code <= 83 || code == 87 || code == 88) { return code; }
	switch (code) {
	case 96: return KEY64_KPENTER;
	case 97: return KEY64_RCTRL;
	case 98: return KEY64_EXT | 0x35;
	case 100: return KEY64_RALT;
	case 102: return KEY64_HOME;
	case 103: return KEY64_UP;
	case 104: return KEY64_PGUP;
	case 105: return KEY64_LEFT;
	case 106: return KEY64_RIGHT;
	case 107: return KEY64_END;
	case 108: return KEY64_DOWN;
	case 109: return KEY64_PGDN;
	case 110: return KEY64_INSERT;
	case 111: return KEY64_DELETE;
	default: return 0;
	}
}

void virtio_input_lost64(struct VIRTIO_INPUT_STATE64 *state)
{
	if (state->mouse) {
		gui64_mouse_event(0, 0, 0);
	} else {
		/* Use the same FIFO as preceding presses, even with a busy TTY. */
		static const uint16_t modifiers[] = {
			0x2a, 0x36, 0x1d, KEY64_RCTRL, 0x38, KEY64_RALT
		};

		for (size_t i = 0; i < sizeof(modifiers) / sizeof(modifiers[0]); i++) {
			aarch64_dispatch_key64(modifiers[i] | 0x80);
		}
	}
	*state = (struct VIRTIO_INPUT_STATE64) { .mouse = state->mouse, .dropping = 1 };
}

static int32_t motion64(int32_t previous, int32_t delta)
{
	int64_t sum = (int64_t) previous + delta;

	if (sum > INT32_MAX) { return INT32_MAX; }
	if (sum < INT32_MIN) { return INT32_MIN; }
	return (int32_t) sum;
}

void virtio_input_event64(struct VIRTIO_INPUT_STATE64 *state, struct VIRTIO_INPUT_EVENT64 event)
{
	uint16_t code = event.code;

	if (event.type == EV_SYN64) {
		if (code == SYN_DROPPED64) {
			arch64_dbg_puts("virtio-input: SYN_DROPPED\n");
			virtio_input_lost64(state);
		} else if (code == SYN_REPORT64) {
			if (state->mouse && !state->dropping) {
				gui64_mouse_event(state->dx, state->dy, state->buttons);
			}
			state->dx = state->dy = state->dropping = 0;
		}
		return;
	}
	if (state->dropping) { return; }
	if (state->mouse && event.type == EV_REL64) {
		if (code == 0) { state->dx = motion64(state->dx, event.value); }
		if (code == 1) { state->dy = motion64(state->dy, event.value); }
	}
	if (event.type != EV_KEY64 || event.value < 0 || event.value > 2) { return; }
	if (state->mouse) {
		if (code >= BTN_LEFT64 && code <= BTN_LEFT64 + 2) {
			int mask = 1 << (code - BTN_LEFT64);

			if (event.value) { state->buttons |= mask; }
			else { state->buttons &= ~mask; }
		}
	} else {
		uint16_t key = scancode64(code);

		/* Repeat text and movement without cycling the GUI shortcuts. */
		if (!key || (event.value == 2 && (key == 0x57 || key == 0x58))) { return; }
		aarch64_dispatch_key64(event.value ? key : key | 0x80);
	}
}
