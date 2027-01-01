#include <arch/arch64.h>
#include <arch/platform64.h>
#include <block64.h>
#include <bootinfo64.h>
#include <console64.h>
#include <graphic64.h>
#include <gui64.h>
#include <memory64.h>
#include <arch/aarch64_boot64.h>
#include <arch/aarch64_virt64.h>
#include <arch/aarch64_memory64.h>

_Static_assert(KERNEL_RAM_BASE64 == VIRT_RAM_BASE64, "virt kernel RAM base");
static struct VIRT_BOARD64 board64;

static void address64(uint64_t value)
{
	char text[] = "0x0000000000000000";

	for (int i = 17; i >= 2; i--) {
		text[i] = "0123456789abcdef"[value & 15];
		value >>= 4;
	}
	arch64_dbg_puts(text);
}

static void stop64(const char *reason)
{
	arch64_dbg_puts("virt: rejected ");
	arch64_dbg_puts(reason);
	arch64_dbg_puts("\n");
	for (;;) { arch64_halt(); }
}

void arch64_panic_blink(int code)
{
	arch64_dbg_puts("virt: panic code=");
	aarch64_boot_log_hex64((uint32_t) code);
	arch64_dbg_puts("\n");
	for (;;) { arch64_halt(); }
}

/* The boot regression compares the same ADR instruction across aliases. */
static __attribute__((noinline)) void trace_mmu64(void)
{
	uintptr_t pc;
	uint64_t control;

	__asm__ volatile ("adr %0, .\n\tmrs %1, sctlr_el1" : "=r" (pc), "=r" (control));
	arch64_dbg_puts((control & 1) ? "virt: MMU on pc=" : "virt: MMU off pc=");
	address64(pc);
	arch64_dbg_puts("\n");
}

int aarch64_block_probe64(const struct BLOCK64_OPS **out)
{
	return virtio_blk_probe64(&board64, out);
}

void arch64_irqctl_init(void)
{
	/* With secure=off the enabled GICv2 group is Group 0. */
	aarch64_gic_init64(arch64_phys_to_virt(board64.distributor.start),
		arch64_phys_to_virt(board64.cpu.start), GIC_GROUP0_64);
}

void aarch64_main(void)
{
	uint64_t el;
	const char *reason;
	uintptr_t limit = VIRT_RAM_BASE64 + AARCH64_RAM_BYTES64;
	extern char __image_start[], __image_end[];
	uintptr_t dtb = boot_dtb_ptr;
	char level[] = "EL0";

	__asm__ volatile ("mrs %0, CurrentEL" : "=r" (el));
	level[2] += (char) (el >> 2);
	arch64_dbg_puts("Mowkow OS / QEMU virt / AArch64 ");
	arch64_dbg_puts(level);
	arch64_dbg_puts(" dtb=");
	address64(dtb);
	arch64_dbg_puts("\n");

	if ((dtb & 7) || dtb < VIRT_RAM_BASE64 || dtb >= limit) { stop64("DTB address"); }
	if (dtb < (uintptr_t) __image_start) {
		limit = (uintptr_t) __image_start;
	} else if (dtb < (uintptr_t) __image_end) {
		stop64("DTB overlaps kernel");
	}
	if (virt_parse_dtb64((const void *) dtb, limit - dtb, &board64, &reason)) {
		stop64(reason);
	}
	boot_dtb_ptr = 0;
	arch64_dbg_puts("virt: RAM [");
	address64(board64.ram.start);
	arch64_dbg_puts(", ");
	address64(board64.ram.end);
	arch64_dbg_puts(")\n");
	if (board64.ram.end != VIRT_RAM_BASE64 + AARCH64_RAM_BYTES64) {
		stop64("RAM size (require 1 GiB)");
	}
	arch64_dbg_puts("virt: DTB OK\n");
	trace_mmu64();
	if (virt_mmu_init64(&board64)) { stop64("MMIO mapping"); }
	arch64_enter_high();
}

void aarch64_high_main(void)
{
	struct BOOTINFO64 bootinfo;
	const uint8_t *font;

	arch64_mmu_finish_high();
	trace_mmu64();
	if (virt_mmu_self_test64(&board64)) { stop64("MMU self-test"); }
	arch64_dbg_puts("virt: RAM and MMIO high, low aliases absent, EL0 denied\n");
	arch64_cpu_init();
	aarch64_boot_scheduler64();
	/* The UART has a bounded but potentially slow polling path. Never
	 * print the timer heartbeat from IRQ context.
	 */
	arch64_timer_set_debug_output(0);
	arch64_dbg_puts("virt: pool [");
	address64(arch64_virt_to_phys(memman64.pool_start));
	arch64_dbg_puts(", ");
	address64(arch64_virt_to_phys(memman64.pool_end));
	arch64_dbg_puts(")\n");
	arch64_irq_enable();
	if (aarch64_boot_smoke_scheduler64() || aarch64_scheduler_finish_probe64()) {
		arch64_irq_disable();
		stop64("timer or scheduler self-test");
	}
	if (virt_ramfb_init64(&board64, &bootinfo)) { stop64("fw_cfg etc/ramfb"); }
	if (block64_init()) { stop64("virtio-blk unavailable"); }
	arch64_dbg_puts("virt: virtio-blk ready\n");
	if (aarch64_boot_mount64(1, &font)) { stop64("UNIX mounts or font"); }
	if (virtio_blk_boot_error64()) { stop64("virtio-blk I/O"); }
	arch64_dbg_puts("virt: ext2 / FAT32 /boot tmpfs /tmp devfs /dev OK\n");
	arch64_dbg_puts("virt: /boot/H04.FNT OK\n");
	arch64_dbg_puts("virt: ramfb ready\n");
	virtio_input_init64(&board64);
	init_palette64();
	aarch64_boot_console64(&bootinfo, 1);
	for (;;) {
		int busy = virtio_input_poll64();

		console64_cursor_update(arch64_timer_ticks());
		console64_reap_closed();
		if (!gui64_present() && !busy && !aarch64_desktop_yield64()) {
			arch64_halt();
		}
	}
}

int platform_poweroff64(void)
{
	register uint64_t function __asm__("x0") = 0x84000008U;

	/* Only the HVC conduit is accepted by the virt DTB parser.
	 * PSCI SYSTEM_OFF never returns on success.
	 */
	if (!board64.psci_hvc) { return -95; }
	__asm__ volatile ("dsb sy\n\thvc #0"
		: "+r" (function)
		:
		: "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9",
		  "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17",
		  "memory", "cc");
	return -5;
}
