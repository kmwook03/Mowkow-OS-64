#ifndef MOWKOW64_ARCH_AARCH64_BOOT64_H
#define MOWKOW64_ARCH_AARCH64_BOOT64_H

#include <stdint.h>

struct BOOTINFO64;
struct BLOCK64_OPS;
struct SHEET64;
struct XHCI64_HID_RESULT;

/* Run once in the boot task. Start scheduling before probing storage, mount
 * after block64_init(), and publish the console only with a live framebuffer.
 */
void aarch64_boot_scheduler64(void);
int aarch64_block_probe64(const struct BLOCK64_OPS **out);
/* Strict boots require ext2, /boot, /tmp and /dev. Pi cards may fall back to FAT. */
int aarch64_boot_mount64(int require_unix, const uint8_t **font);
void aarch64_boot_console64(const struct BOOTINFO64 *bootinfo, int windowed);
/* Task-context input poller only, after console startup. */
void aarch64_dispatch_key64(uint16_t key);
/* After polling and presentation. Returns nonzero if a peer was ready. */
int aarch64_desktop_yield64(void);

#define AARCH64_TIMER_PPI64 30U
#define AARCH64_TIMER_HZ64 100U

/* Boot task only. Snapshot before emitting any potentially blocking output. */
struct AARCH64_SCHED_SAMPLE64 {
	uint64_t ticks, switches, main, worker, fp_a, fp_b;
};

void aarch64_scheduler_sample64(struct AARCH64_SCHED_SAMPLE64 *sample);
/* Main task only, once the last sleep/wake sample has been collected. */
int aarch64_scheduler_finish_probe64(void);
uint32_t aarch64_timer_interval64(void);
uint32_t aarch64_timer_control64(void);
int aarch64_boot_smoke_scheduler64(void);

enum GIC_GROUP64 { GIC_GROUP0_64, GIC_GROUP1_64 };

/* Boot only, with mapped device pages and IRQs masked. */
void aarch64_gic_init64(uintptr_t distributor, uintptr_t cpu, enum GIC_GROUP64 group);

/* Pi 5 GPIO works before and after the high-half switch. */
void aarch64_act_led_set64(int on);
/* The physical counter needs neither a scheduler nor IRQs. */
uint64_t aarch64_boot_counter64(void);
uint64_t aarch64_boot_frequency64(void);
void aarch64_boot_relax64(void);
void aarch64_boot_log_hex64(uint32_t value);

/* Preserve boot dependencies: storage after FAT mount; sheet probes after memory
 * and framebuffer setup, before live GUI creation. The window font has kernel
 * lifetime. GUI pixels are checked only after the console sheet is published.
 * Keyboard probe needs a configured controller and consumes one press/release;
 * its FIFO is private. Synthetic sheet/mouse checks remain in default builds.
 */
int aarch64_boot_smoke_sheet64(void);
int aarch64_boot_smoke_mouse64(void);
int aarch64_boot_smoke_framebuffer64(const struct BOOTINFO64 *bootinfo);
int aarch64_boot_smoke_window64(const struct BOOTINFO64 *bootinfo,
	const uint8_t *font);
int aarch64_boot_smoke_gui64(const struct BOOTINFO64 *bootinfo,
	struct SHEET64 *console_sheet);
int aarch64_boot_smoke_keyboard64(uintptr_t rp1_base, uint32_t slot_id,
	const struct XHCI64_HID_RESULT *hid);
#if MOWKOW64_BOOT_TESTS
/* Mutates M4TEST.TXT; call only with disposable test media. Returns 1 when a
 * prior boot's payload is verified, 0 after writing, or a negative failure.
 */
int aarch64_boot_smoke_storage64(void);
#endif

#endif
