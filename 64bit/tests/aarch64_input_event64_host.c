#include <arch/aarch64_boot64.h>
#include <arch/arch64.h>
#include <arch/virtio_input64.h>
#include <assert.h>
#include <gui64.h>
#include <keyboard64.h>
#include <string.h>

static unsigned int nkeys64, reports64, losses64;
static uint16_t keys64[32];
static int32_t x64, y64, buttons64;

void aarch64_dispatch_key64(uint16_t key)
{
	assert(nkeys64 < 32);
	keys64[nkeys64++] = key;
	keyboard64_track_modifier(key);
}

void gui64_mouse_event(int32_t x, int32_t y, int32_t buttons)
{
	reports64++;
	x64 = x;
	y64 = y;
	buttons64 = buttons;
}

void arch64_dbg_puts(const char *s)
{
	assert(strstr(s, "SYN_DROPPED"));
	losses64++;
}

static void send64(struct VIRTIO_INPUT_STATE64 *s, uint16_t type, uint16_t code, int32_t value)
{
	virtio_input_event64(s, (struct VIRTIO_INPUT_EVENT64) { type, code, value });
}

int main(void)
{
	struct VIRTIO_INPUT_STATE64 k = { 0 }, m = { .mouse = 1 };
	const uint16_t expected[] = {
		0x2a, 0x39, 0xb9, 0xaa, 0x14b, 0x14b, 0x1cb, 0x58, 0xd8, 0x11d, 0x138
	};

	send64(&k, 1, 42, 1);
	assert(keyboard64_shift());
	send64(&k, 1, 57, 1);
	send64(&k, 1, 57, 0);
	send64(&k, 1, 42, 0);
	assert(!keyboard64_shift());
	send64(&k, 1, 105, 1);
	send64(&k, 1, 105, 2);
	send64(&k, 1, 105, 0);
	send64(&k, 1, 88, 1);
	send64(&k, 1, 88, 2);
	send64(&k, 1, 88, 0);
	send64(&k, 1, 97, 1);
	send64(&k, 1, 100, 1);
	send64(&k, 1, 0xffff, 1);
	send64(&k, 1, 28, -1);
	send64(&k, 1, 28, 3);
	assert(nkeys64 == 11 && !memcmp(keys64, expected, sizeof(expected)));
	assert(keyboard64_ctrl() && keyboard64_alt());
	send64(&k, 0, 3, 0);
	assert(!keyboard64_ctrl() && !keyboard64_alt() && losses64 == 1);
	unsigned int after = nkeys64;

	send64(&k, 1, 30, 1);
	send64(&k, 0, 0, 0);
	send64(&k, 1, 28, 1);
	assert(nkeys64 == after + 1 && keys64[after] == 0x1c);

	send64(&m, 2, 0, 15);
	send64(&m, 2, 0, -5);
	send64(&m, 2, 1, -4);
	send64(&m, 1, 272, 1);
	send64(&m, 1, 274, 1);
	send64(&m, 0, 1, 0);
	assert(!reports64);
	send64(&m, 0, 0, 0);
	assert(reports64 == 1 && x64 == 10 && y64 == -4 && buttons64 == 5);
	send64(&m, 1, 274, 0);
	send64(&m, 0, 0, 0);
	assert(reports64 == 2 && !x64 && !y64 && buttons64 == 1);
	send64(&m, 2, 0, INT32_MAX);
	send64(&m, 2, 0, 1);
	send64(&m, 2, 1, INT32_MIN);
	send64(&m, 2, 1, -1);
	send64(&m, 0, 0, 0);
	assert(reports64 == 3 && x64 == INT32_MAX && y64 == INT32_MIN && buttons64 == 1);
	send64(&m, 2, 0, 1);
	send64(&m, 0, 3, 0);
	send64(&m, 1, 272, 1);
	send64(&m, 0, 0, 0);
	assert(losses64 == 2 && reports64 == 4 && !x64 && !y64 && !buttons64);
	return 0;
}
