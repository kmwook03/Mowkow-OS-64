/* QEMU enables PL011 transmission at reset. Boot and task output only. */
#include <arch/aarch64_poll64.h>
#include <arch/aarch64_memory64.h>
#include <arch/aarch64_virt64.h>
#include "../platform_io64.h"

#define PL011_FR64 0x18U
#define PL011_TXFF64 (1U << 5)

static volatile int failed64;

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

/* A failure before the jump must remain inspectable after TTBR0 is cleared. */
static const char *uart_label64(const char *label)
{
	uintptr_t address = (uintptr_t) label;

	if (address >= VIRT_RAM_BASE64 && address < VIRT_RAM_BASE64 + AARCH64_RAM_BYTES64) {
		return (const char *) arch64_phys_to_virt(address);
	}
	return label;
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
	while (!failed64 && *s != 0) {
		value = a64_read32_64(flags);
		if (status || poll_deadline_expired64(&deadline, a64_counter64())) {
			failed64 = 1;
			aarch64_poll_record64((struct AARCH64_POLL_RECORD64) {
				uart_label64("pl011"), uart_label64("tx"), uart_label64("UARTFR"),
				flags, value, status ? status : -110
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

void arch64_console_putc(char c)
{
	char text[] = { c, 0 };

	arch64_dbg_puts(c == '\n' ? "\r\n" : text);
}
