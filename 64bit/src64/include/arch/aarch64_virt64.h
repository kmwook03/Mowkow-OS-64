#ifndef MOWKOW64_ARCH_AARCH64_VIRT64_H
#define MOWKOW64_ARCH_AARCH64_VIRT64_H

#include <stddef.h>
#include <stdint.h>

#define VIRT_RAM_BASE64 0x40000000ULL
#define VIRT_PL011_BASE64 0x09000000ULL
#define VIRT_SLOTS64 32U
#define VIRT_DTB_MAX64 (2U << 20)

extern uintptr_t boot_dtb_ptr;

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

/* Call once after validating the RAM and PL011 ranges, with IRQs masked. */
void virt_mmu_init64(void);

/* Boot only. On failure leave board untouched and identify the rejected item.
 * No references to the blob survive a successful parse.
 */
int virt_parse_dtb64(const void *blob, size_t available,
	struct VIRT_BOARD64 *board, const char **reason);

#endif
