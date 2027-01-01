#include <assert.h>
#include <string.h>
#include "../src64/arch/aarch64/virt/ramfb64.c"

#define BASE64 0xffffff8009020000ULL

static uint8_t directory64[132] = {
	[3] = 2, [7] = 28, [9] = 32, [71] = 28, [73] = 33
};
static uint16_t key64;
static size_t offset64;
static uint64_t ticks64;
static uint32_t features64 = 3;
static int barriers64, result64, recorded64;

uint64_t a64_frequency64(void) { return 5; }
uint64_t a64_counter64(void) { return ticks64; }
void a64_relax64(void) { ticks64++; }
void a64_barrier64(void) { barriers64++; }

uintptr_t a64_physical64(uintptr_t address)
{
	if (address == (uintptr_t) &dma64) { return 0x40110000; }
	assert(address == (uintptr_t) &config64);
	return 0x40111000;
}

void a64_write16_64(uintptr_t address, uint16_t value)
{
	assert(address == BASE64 + 8);
	key64 = value;
	offset64 = 0;
}

uint32_t a64_read32_64(uintptr_t address)
{
	uint32_t value;

	assert(address == BASE64);
	if (key64 == 0) { return 0x554d4551; }
	if (key64 == 0x100) { return features64; }
	assert(key64 == 0x1900 && offset64 <= sizeof(directory64) - 4);
	memcpy(&value, directory64 + offset64, 4);
	offset64 += 4;
	return value;
}

void a64_write32_64(uintptr_t address, uint32_t value)
{
	static const uint8_t access[] = {
		0, 33, 0, 24, 0, 0, 0, 28, 0, 0, 0, 0, 0x40, 0x11, 0x10, 0
	};
	static const uint8_t wire[] = {
		0, 0, 0, 0, 0x60, 0, 0, 0, '4', '2', 'R', 'X', 0, 0, 0, 0,
		0, 0, 4, 0, 0, 0, 3, 0, 0, 0, 16, 0
	};

	assert(barriers64 == 1);
	if (address == BASE64 + 16) { assert(!value); return; }
	assert(address == BASE64 + 20 && value == 0x1140);
	assert(memcmp(&dma64, access, sizeof(access)) == 0);
	assert(memcmp(&config64, wire, sizeof(wire)) == 0);
	if (result64 != -110) { dma64.control = result64 ? 0x01000000 : 0; }
}

void aarch64_poll_fail64(const char *device, const char *stage, const char *name,
	uintptr_t address, uint64_t value, int error)
{
	assert(!strcmp(device, "fw_cfg") && !strcmp(stage, "ramfb"));
	assert(!strcmp(name, "control") && address == (uintptr_t) &dma64.control);
	assert(value == (error == -5 ? 1U : 0x210018U));
	recorded64 = error;
}

int main(void)
{
	struct VIRT_BOARD64 board = {
		.ram = { 0x40000000, 0x602fffff }, .fw_cfg = { 0x9020000, 0x9020018 }
	};
	struct BOOTINFO64 info = { .vram = 1 };

	assert(virt_ramfb_init64(&board, &info) == -22);
	board.ram.end++;
	features64 = 1;
	assert(virt_ramfb_init64(&board, &info) == -95);
	features64 = 3;
	directory64[0] = 1;
	assert(virt_ramfb_init64(&board, &info) == -22);
	directory64[0] = 0;
	memcpy(directory64 + 12, "etc/ramfb2", 11);
	assert(virt_ramfb_init64(&board, &info) == -19);
	memcpy(directory64 + 76, "etc/ramfb", 10);
	directory64[71] = 32;
	assert(virt_ramfb_init64(&board, &info) == -22);
	directory64[71] = 28;
	directory64[73] = 1;
	assert(virt_ramfb_init64(&board, &info) == -22);
	directory64[73] = 33;
	directory64[21] = 0;
	assert(virt_ramfb_init64(&board, &info) == -22);
	directory64[21] = '2';
	assert(!submitted64 && info.vram == 1);

	for (int i = 0; i < 3; i++) {
		/* Simulate a cold reset between device outcomes. */
		submitted64 = barriers64 = recorded64 = 0;
		ticks64 = UINT64_MAX - 2;
		result64 = i == 0 ? -5 : (i == 1 ? -110 : 0);
		assert(virt_ramfb_init64(&board, &info) == result64);
		assert(recorded64 == result64 && barriers64 == 2);
		assert(virt_ramfb_init64(&board, &info) == -16);
		if (result64) { assert(info.vram == 1); }
		if (result64 == -110) { assert(ticks64 == 2); }
	}
	assert(info.vram == 0xffffff8060000000ULL && info.reserved2 == 3145728);
	assert(info.scrnx == 1024 && info.scrny == 768 && info.bytes_per_scanline == 4096);
	assert(info.bpp == 32 && info.framebuffer_type == 1);
	return 0;
}
