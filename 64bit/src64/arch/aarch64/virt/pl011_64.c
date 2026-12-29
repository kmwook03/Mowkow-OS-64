/* QEMU enables PL011 transmission at reset. Boot owns the port, IRQs masked. */
#include <arch/aarch64_poll64.h>
#include <arch/aarch64_virt64.h>
#include "../platform_io64.h"

#define PL011_FR64 0x18U
#define PL011_TXFF64 (1U << 5)

static int failed64;

static uintptr_t uart_address64(void)
{
	uintptr_t pc;

#ifdef AARCH64_IO_HOST_TEST
	extern uintptr_t test_pc64;
	pc = test_pc64;
#else
	__asm__ volatile ("adr %0, ." : "=r" (pc));
#endif
	if (pc >= ARCH64_KERNEL_VA_BASE) { return arch64_phys_to_virt(VIRT_PL011_BASE64); }
	return VIRT_PL011_BASE64;
}

void arch64_dbg_puts(const char *s)
{
	struct POLL_DEADLINE64 deadline;
	uintptr_t base = uart_address64();
	uintptr_t flags = base + PL011_FR64;
	uint32_t value;
	int status;

	if (failed64 || s == NULL || *s == 0) { return; }
	/* One deadline for the whole message, including partial transmission. */
	status = poll_deadline_init64(&deadline, a64_counter64(), a64_frequency64(), 1, 1);
	while (*s != 0) {
		value = a64_read32_64(flags);
		if (status || poll_deadline_expired64(&deadline, a64_counter64())) {
			failed64 = 1;
			aarch64_poll_record64((struct AARCH64_POLL_RECORD64) {
				"pl011", "tx", "UARTFR", flags, value, status ? status : -110
			});
			return;
		}
		if (value & PL011_TXFF64) {
			a64_relax64();
			continue;
		}
		a64_write32_64(base, (uint8_t) *s++);
	}
}
