/* QEMU virt's coherent fw_cfg MMIO interface. Only the boot task selects files. */
#include <arch/aarch64_memory64.h>
#include <arch/aarch64_poll64.h>
#include <arch/aarch64_virt64.h>
#include <bootinfo64.h>
#include <framebuffer64.h>
#include <kstring64.h>
#include "../platform_io64.h"

#define WIDTH64 1024U
#define HEIGHT64 768U
#define STRIDE64 (WIDTH64 * 4U)
#define CAPACITY64 (HEIGHT64 * STRIDE64)
#define XRGB8888_64 0x34325258U /* DRM fourcc XR24 */
#define FW_SELECTOR64 8U
#define FW_DMA64 16U
#define FW_FILE_DIR64 0x19U
#define FW_DMA_SELECT64 8U
#define FW_DMA_WRITE64 16U

/* Reserve the first pages beyond the allocator in the direct map. */
_Static_assert(STRIDE64 <= UINT16_MAX && HEIGHT64 <= UINT16_MAX &&
	CAPACITY64 <= AARCH64_RAM_BYTES64 - MEMMAN64_EARLY_END, "ramfb geometry");

struct FW_FILE64 {
	uint32_t size;
	uint16_t selector, reserved;
	char name[56];
};

struct RAMFB_CONFIG64 {
	uint64_t address;
	uint32_t fourcc, flags, width, height, stride;
} __attribute__((packed));

struct FW_DMA_ACCESS64 {
	volatile uint32_t control;
	uint32_t length;
	uint64_t address;
};

_Static_assert(sizeof(struct FW_FILE64) == 64, "fw_cfg file layout");
_Static_assert(sizeof(struct RAMFB_CONFIG64) == 28, "ramfb wire layout");
_Static_assert(sizeof(struct FW_DMA_ACCESS64) == 16, "fw_cfg DMA layout");

/* No cancellation exists. Keep both objects alive even on timeout. */
static struct RAMFB_CONFIG64 config64 __attribute__((aligned(8)));
static struct FW_DMA_ACCESS64 dma64;
static int submitted64;

static int find_ramfb64(uintptr_t base, uint16_t *selector)
{
	uint32_t count, signature;

	a64_write16_64(base + FW_SELECTOR64, 0);
	signature = a64_read32_64(base);
	if (memcmp(&signature, "QEMU", 4)) { return -19; }
	a64_write16_64(base + FW_SELECTOR64, __builtin_bswap16(1));
	/* The feature bitmap alone is little endian. */
	if (!(a64_read32_64(base) & 2U)) { return -95; }
	a64_write16_64(base + FW_SELECTOR64, __builtin_bswap16(FW_FILE_DIR64));
	count = __builtin_bswap32(a64_read32_64(base));
	if (count > 0x4000U - 0x20U) { return -22; }
	*selector = 0;
	for (uint32_t i = 0; i < count; i++) {
		struct FW_FILE64 file;

		for (size_t j = 0; j < sizeof(file); j += 4) {
			uint32_t word = a64_read32_64(base);

			memcpy((uint8_t *) &file + j, &word, sizeof(word));
		}
		if (memcmp(file.name, "etc/ramfb", sizeof("etc/ramfb"))) { continue; }
		if (*selector || __builtin_bswap32(file.size) != sizeof(config64)) { return -22; }
		*selector = __builtin_bswap16(file.selector);
		if (*selector < 0x20 || *selector >= 0x4000) { return -22; }
	}
	return *selector ? 0 : -19;
}

static int configure64(uintptr_t base, uint16_t selector)
{
	struct POLL_DEADLINE64 deadline;
	uintptr_t descriptor = a64_physical64((uintptr_t) &dma64);
	uintptr_t data = a64_physical64((uintptr_t) &config64);
	uint32_t command = ((uint32_t) selector << 16) | FW_DMA_SELECT64 | FW_DMA_WRITE64;

	if (!aarch64_ram_span64(descriptor, sizeof(dma64)) ||
		!aarch64_ram_span64(data, sizeof(config64)) ||
		poll_deadline_init64(&deadline, a64_counter64(), a64_frequency64(), 1, 1)) {
		return -22;
	}
	dma64.control = __builtin_bswap32(command);
	dma64.length = __builtin_bswap32(sizeof(config64));
	dma64.address = __builtin_bswap64(data);
	submitted64 = 1;
	a64_barrier64();
	/* Writing the low half starts the transfer. */
	a64_write32_64(base + FW_DMA64, __builtin_bswap32(descriptor >> 32));
	a64_write32_64(base + FW_DMA64 + 4, __builtin_bswap32((uint32_t) descriptor));
	a64_barrier64();
	for (;;) {
		uint32_t status = __builtin_bswap32(dma64.control);

		if (!status) { return 0; }
		if ((status & 1) || poll_deadline_expired64(&deadline, a64_counter64())) {
			int error = (status & 1) ? -5 : -110;

			aarch64_poll_fail64("fw_cfg", "ramfb", "control",
				(uintptr_t) &dma64.control, status, error);
			return error;
		}
		a64_relax64();
	}
}

int virt_ramfb_init64(const struct VIRT_BOARD64 *board, struct BOOTINFO64 *info)
{
	struct BOOTINFO64 candidate = {
		.scrnx = WIDTH64, .scrny = HEIGHT64, .bytes_per_scanline = STRIDE64,
		.bpp = 32, .framebuffer_type = 1, .reserved2 = CAPACITY64,
		.vram = arch64_phys_to_virt(MEMMAN64_POOL_END)
	};
	struct FRAMEBUFFER64 fb;
	uintptr_t base;
	uint16_t selector;
	int error;

	if (submitted64) { return -16; }
	if (!board || !info || board->ram.start != KERNEL_RAM_BASE64 ||
		board->ram.end < MEMMAN64_POOL_END + CAPACITY64 ||
		framebuffer_boot64(&fb, &candidate)) { return -22; }
	base = arch64_phys_to_virt(board->fw_cfg.start);
	error = find_ramfb64(base, &selector);
	if (error) { return error; }
	config64 = (struct RAMFB_CONFIG64) {
		.address = __builtin_bswap64(MEMMAN64_POOL_END),
		.fourcc = __builtin_bswap32(XRGB8888_64),
		.width = __builtin_bswap32(WIDTH64), .height = __builtin_bswap32(HEIGHT64),
		.stride = __builtin_bswap32(STRIDE64)
	};
	error = configure64(base, selector);
	if (error) { return error; }
	*info = candidate;
	return 0;
}
