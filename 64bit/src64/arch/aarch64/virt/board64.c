#include <arch/arch64.h>
#include <arch/aarch64_boot64.h>
#include <arch/aarch64_virt64.h>

void arch64_panic_blink(int code)
{
	arch64_dbg_puts("virt: panic code=");
	aarch64_boot_log_hex64((uint32_t) code);
	arch64_dbg_puts("\n");
	for (;;) { arch64_halt(); }
}

void aarch64_main(void)
{
	uint64_t el;
	char level[] = "EL0";

	__asm__ volatile ("mrs %0, CurrentEL" : "=r" (el));
	level[2] += (char) (el >> 2);
	arch64_dbg_puts("Mowkow OS / QEMU virt / AArch64 ");
	arch64_dbg_puts(level);
	arch64_dbg_puts(" dtb=");
	aarch64_boot_log_hex64((uint32_t) boot_dtb_ptr);
	arch64_dbg_puts("\n");
	for (;;) { arch64_halt(); }
}
