#ifndef MOWKOW64_ARCH_AARCH64_VIRT64_H
#define MOWKOW64_ARCH_AARCH64_VIRT64_H

#include <stddef.h>
#include <stdint.h>

#define VIRT_RAM_BASE64 0x40000000ULL
#define VIRT_PL011_BASE64 0x09000000ULL
#define VIRT_SLOTS64 32U
#define VIRT_DTB_MAX64 (2U << 20)

extern uintptr_t boot_dtb_ptr;
struct BLOCK64_OPS;
struct BOOTINFO64;

/* Physical, half-open ranges. Slot order does not imply device identity. */
struct VIRT_RANGE64 {
	uint64_t start, end;
};

struct VIRT_BOARD64 {
	struct VIRT_RANGE64 ram, uart, distributor, cpu, fw_cfg;
	struct VIRT_RANGE64 slots[VIRT_SLOTS64];
	uint32_t timer_irq;
	int psci_hvc;
};

#define VIRT_MMIO_COUNT64 (4U + VIRT_SLOTS64)

/* Internal iteration over all boot resources, in no particular device order. */
static inline struct VIRT_RANGE64 virt_mmio_range64(const struct VIRT_BOARD64 *b, size_t i)
{
	switch (i) {
	case 0: return b->uart;
	case 1: return b->distributor;
	case 2: return b->cpu;
	case 3: return b->fw_cfg;
	default: return i < VIRT_MMIO_COUNT64 ? b->slots[i - 4] : (struct VIRT_RANGE64) { 0 };
	}
}

/* Boot task only, once after the MMU switch. Publish after DMA completion. */
int virt_ramfb_init64(const struct VIRT_BOARD64 *board, struct BOOTINFO64 *info);

/* Desktop task only. Probe once, then service one bounded batch per device.
 * Poll returns nonzero if another pass may be needed before idle.
 */
void virtio_input_init64(const struct VIRT_BOARD64 *board);
int virtio_input_poll64(void);

/* Boot task, after the scheduler starts. Publish only a flush-capable disk. */
int virtio_blk_probe64(const struct VIRT_BOARD64 *board, const struct BLOCK64_OPS **out);
int virtio_blk_boot_error64(void);

/* Boot only, IRQs masked. Validate the DTB before mapping, test after the jump. */
int virt_mmu_init64(const struct VIRT_BOARD64 *board);
int virt_mmu_self_test64(const struct VIRT_BOARD64 *board);

/* Boot only. On failure leave board untouched and identify the rejected item.
 * No references to the blob survive a successful parse.
 */
int virt_parse_dtb64(const void *blob, size_t available,
	struct VIRT_BOARD64 *board, const char **reason);

#endif
