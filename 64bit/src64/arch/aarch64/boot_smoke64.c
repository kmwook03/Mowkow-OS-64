/* AArch64 boot self-checks; live display probes run before GUI publication. */
#include <arch/aarch64_boot64.h>
#include <arch/arch64.h>
#include <arch/aarch64_poll64.h>
#include <mtask64.h>
#include <bootinfo64.h>
#include <fd64.h>
#include <graphic64.h>
#include <memory64.h>
#include <sheet64.h>
#include <stddef.h>
#include <stdint.h>
#include <window64.h>

#define SHEET_SMOKE_WIDTH64 4U
#define SHEET_SMOKE_HEIGHT64 2U
#define SHEET_SMOKE_STRIDE64 24U
#define STRIP_SMOKE_WIDTH64 160U
#define STRIP_SMOKE_HEIGHT64 32U
#define WINDOW_SMOKE_WIDTH64 320U
#define WINDOW_SMOKE_HEIGHT64 96U

static uint8_t sheet_smoke_vram64[SHEET_SMOKE_STRIDE64 * SHEET_SMOKE_HEIGHT64]
	__attribute__((aligned(4)));
static uint8_t sheet_smoke_buffer64[SHEET_SMOKE_WIDTH64 * SHEET_SMOKE_HEIGHT64];
static uint8_t strip_smoke_buffer64[STRIP_SMOKE_WIDTH64 * STRIP_SMOKE_HEIGHT64];
static uint8_t window_smoke_buffer64[WINDOW_SMOKE_WIDTH64 * WINDOW_SMOKE_HEIGHT64];

#if MOWKOW64_BOOT_TESTS
int aarch64_boot_smoke_storage64(void)
{
	static const char payload[] = "Mowkow OS M4 SDHCI write smoke\n";
	struct FDHANDLE64 fh;
	char buffer[sizeof(payload) - 1];
	size_t i;
	size_t n;

	if (fd64_open(&fh, "M4TEST.TXT") != 0) {
		if (fh.info.size != sizeof(payload) - 1) {
			return -2;
		}
		n = fd64_read(&fh, buffer, sizeof(buffer));
		if (n != sizeof(buffer)) {
			return -2;
		}
		for (i = 0; i < sizeof(buffer); i++) {
			if (buffer[i] != payload[i]) {
				return -2;
			}
		}
		return 1; /* A previous boot wrote and synced this exact payload. */
	}
	if (fd64_create(&fh, "M4TEST.TXT") == 0 ||
			fd64_write(&fh, payload, sizeof(payload) - 1) !=
				sizeof(payload) - 1 || fd64_sync() < 0) {
		return -1;
	}
	/* Re-open through fd64 so the directory entry and length are checked too. */
	if (fd64_open(&fh, "M4TEST.TXT") == 0 ||
			fh.info.size != sizeof(payload) - 1 ||
			fd64_read(&fh, buffer, sizeof(buffer)) != sizeof(buffer)) {
		return -1;
	}
	for (i = 0; i < sizeof(buffer); i++) {
		if (buffer[i] != payload[i]) {
			return -1;
		}
	}
	return 0;
}
#endif

int aarch64_boot_smoke_sheet64(void)
{
	struct SHTCTL64 *ctl;
	struct SHEET64 *sheet;
	uint32_t *row0;
	uint32_t *row1;
	unsigned int i;

	for (i = 0; i < sizeof(sheet_smoke_vram64); i++) {
		sheet_smoke_vram64[i] = 0x5aU;
	}
	sheet_smoke_buffer64[0] = 1U;
	sheet_smoke_buffer64[1] = 2U;
	sheet_smoke_buffer64[2] = 4U;
	sheet_smoke_buffer64[3] = 7U;
	sheet_smoke_buffer64[4] = 8U;
	sheet_smoke_buffer64[5] = 9U;
	sheet_smoke_buffer64[6] = 14U;
	sheet_smoke_buffer64[7] = 16U;
	ctl = shtctl64_init(&memman64, sheet_smoke_vram64, sizeof(sheet_smoke_vram64),
		SHEET_SMOKE_WIDTH64,
		SHEET_SMOKE_HEIGHT64, SHEET_SMOKE_STRIDE64, 32U);
	if (ctl == NULL) {
		return -1;
	}
	sheet = sheet64_alloc(ctl);
	if (sheet == NULL) {
		return -2;
	}
	sheet64_setbuf(sheet, sheet_smoke_buffer64, sizeof(sheet_smoke_buffer64),
		SHEET_SMOKE_WIDTH64, SHEET_SMOKE_WIDTH64,
		SHEET_SMOKE_HEIGHT64, -1);
	sheet->vx0 = 0;
	sheet->vy0 = 0;
	sheet64_updown(sheet, 0);
	(void) sheet64_present(ctl, ctl->tile_count);
	row0 = (uint32_t *) (void *) sheet_smoke_vram64;
	row1 = (uint32_t *) (void *) (sheet_smoke_vram64 + SHEET_SMOKE_STRIDE64);
	if (row0[0] != 0x00ff0000U || row0[1] != 0x0000ff00U ||
			row0[2] != 0x000000ffU || row0[3] != 0x00ffffffU ||
			row1[0] != 0x00c6c6c6U || row1[1] != 0x00840000U ||
			row1[2] != 0x00008484U || row1[3] != 0x00000000U) {
		return -3;
	}
	for (i = SHEET_SMOKE_WIDTH64 * 4U; i < SHEET_SMOKE_STRIDE64; i++) {
		if (sheet_smoke_vram64[i] != 0x5aU ||
				sheet_smoke_vram64[SHEET_SMOKE_STRIDE64 + i] != 0x5aU) {
			return -4;
		}
	}
	return 0;
}

int aarch64_boot_smoke_framebuffer64(const struct BOOTINFO64 *bootinfo)
{
	static const uint8_t purple[3] = { 0x80U, 0x20U, 0xc0U };
	struct SHTCTL64 *ctl;
	struct SHEET64 *sheet;
	uint8_t *vram;
	volatile uint32_t *first_row;
	uint32_t x;
	uint32_t y;
	uint32_t y_offset;

	if (bootinfo == NULL || bootinfo->bpp != 32U ||
			bootinfo->scrnx < STRIP_SMOKE_WIDTH64 + 64U ||
			bootinfo->scrny < STRIP_SMOKE_HEIGHT64 + 64U ||
			bootinfo->bytes_per_scanline < bootinfo->scrnx * 4U) {
		return -1;
	}
	set_palette64(PALETTE64_APP_START, PALETTE64_APP_START, purple);
	for (y = 0; y < STRIP_SMOKE_HEIGHT64; y++) {
		for (x = 0; x < STRIP_SMOKE_WIDTH64; x++) {
			if (x < 32U) {
				strip_smoke_buffer64[y * STRIP_SMOKE_WIDTH64 + x] = 1U;
			} else if (x < 64U) {
				strip_smoke_buffer64[y * STRIP_SMOKE_WIDTH64 + x] = 2U;
			} else if (x < 96U) {
				strip_smoke_buffer64[y * STRIP_SMOKE_WIDTH64 + x] = 4U;
			} else if (x < 128U) {
				strip_smoke_buffer64[y * STRIP_SMOKE_WIDTH64 + x] = 7U;
			} else {
				strip_smoke_buffer64[y * STRIP_SMOKE_WIDTH64 + x] = PALETTE64_APP_START;
			}
		}
	}
	y_offset = (uint32_t) bootinfo->scrny - STRIP_SMOKE_HEIGHT64 - 32U;
	vram = (uint8_t *) bootinfo->vram +
		(uintptr_t) y_offset * bootinfo->bytes_per_scanline + 64U * 4U;
	ctl = shtctl64_init(&memman64, vram,
		(size_t) (bootinfo->scrny - y_offset) * bootinfo->bytes_per_scanline -
		(size_t) 64U * 4U, STRIP_SMOKE_WIDTH64,
		STRIP_SMOKE_HEIGHT64, bootinfo->bytes_per_scanline, 32U);
	if (ctl == NULL) {
		return -2;
	}
	sheet = sheet64_alloc(ctl);
	if (sheet == NULL) {
		return -3;
	}
	sheet64_setbuf(sheet, strip_smoke_buffer64, sizeof(strip_smoke_buffer64),
		STRIP_SMOKE_WIDTH64, STRIP_SMOKE_WIDTH64,
		STRIP_SMOKE_HEIGHT64, -1);
	sheet->vx0 = 0;
	sheet->vy0 = 0;
	sheet64_updown(sheet, 0);
	(void) sheet64_present(ctl, ctl->tile_count);
	first_row = (volatile uint32_t *) (void *) vram;
	if (first_row[0] != 0x00ff0000U || first_row[32] != 0x0000ff00U ||
			first_row[64] != 0x000000ffU || first_row[96] != 0x00ffffffU ||
			first_row[128] != 0x008020c0U) {
		return -4;
	}
	return 0;
}

int aarch64_boot_smoke_window64(const struct BOOTINFO64 *bootinfo,
	const uint8_t *font)
{
	struct SHTCTL64 *ctl;
	struct SHEET64 *sheet;
	uint8_t *vram;
	volatile uint32_t *row0;
	volatile uint32_t *row1;
	uint32_t x_offset;
	uint32_t y_offset;
	struct SURFACE64 surface;

	if (bootinfo == NULL || bootinfo->bpp != 32U ||
			bootinfo->scrnx < WINDOW_SMOKE_WIDTH64 + 32U ||
			bootinfo->scrny < WINDOW_SMOKE_HEIGHT64 + 96U) {
		return -1;
	}
	x_offset = (uint32_t) bootinfo->scrnx - WINDOW_SMOKE_WIDTH64 - 32U;
	y_offset = (uint32_t) bootinfo->scrny - WINDOW_SMOKE_HEIGHT64 - 64U;
	vram = (uint8_t *) bootinfo->vram +
		(uintptr_t) y_offset * bootinfo->bytes_per_scanline + x_offset * 4U;
	ctl = shtctl64_init(&memman64, vram,
		(size_t) (bootinfo->scrny - y_offset) * bootinfo->bytes_per_scanline -
		(size_t) x_offset * 4U, WINDOW_SMOKE_WIDTH64,
		WINDOW_SMOKE_HEIGHT64, bootinfo->bytes_per_scanline, 32U);
	if (ctl == NULL) {
		return -2;
	}
	sheet = sheet64_alloc(ctl);
	if (sheet == NULL) {
		return -3;
	}
	window64_set_hangul_font(font);
	sheet64_setbuf(sheet, window_smoke_buffer64, sizeof(window_smoke_buffer64),
		WINDOW_SMOKE_WIDTH64, WINDOW_SMOKE_WIDTH64,
		WINDOW_SMOKE_HEIGHT64, -1);
	surface = sheet64_surface(sheet);
	make_window64(&surface, "머꼬 M7d", 1);
	sheet->vx0 = 0;
	sheet->vy0 = 0;
	sheet64_updown(sheet, 0);
	(void) sheet64_present(ctl, ctl->tile_count);
	row0 = (volatile uint32_t *) (void *) vram;
	row1 = (volatile uint32_t *) (void *) (vram + bootinfo->bytes_per_scanline);
	if (row0[0] != 0x00c6c6c6U || row0[WINDOW_SMOKE_WIDTH64 - 1U] != 0U ||
			row1[1] != 0x00ffffffU) {
		return -4;
	}
	return 0;
}

int aarch64_boot_smoke_gui64(const struct BOOTINFO64 *bootinfo,
	struct SHEET64 *console_sheet)
{
	static const char label[] = "머꼬 M7e GUI console sheet";
	struct SURFACE64 surface;
	volatile uint32_t *row;
	uint32_t x;
	uint32_t y;
	int found;

	surface = (struct SURFACE64) {
		console_sheet->buf, (size_t) console_sheet->bxsize * console_sheet->bysize,
		(uint32_t) console_sheet->bxsize, console_sheet->bxsize, console_sheet->bysize,
		0, 0, console_sheet->bxsize, console_sheet->bysize
	};

	putstr64(&surface, 64, 64, COL64_FFFFFF, label);
	sheet64_refresh(console_sheet, 64, 64, 400, 80);
	/* Refresh only records damage. Present the boot frame before readback;
	 * the live GUI loop and console task have not started yet.
	 */
	(void) sheet64_present(console_sheet->ctl, console_sheet->ctl->tile_count);
	found = 0;
	for (y = 64U; y < 80U && found == 0; y++) {
		row = (volatile uint32_t *) (void *) ((uint8_t *) bootinfo->vram +
			(uintptr_t) y * bootinfo->bytes_per_scanline);
		for (x = 64U; x < 400U; x++) {
			if (console_sheet->buf[y * (uint32_t) console_sheet->bxsize + x] ==
					COL64_FFFFFF) {
				if (row[x] != 0x00ffffffU) {
					return -2;
				}
				found = 1;
				break;
			}
		}
	}
	return found != 0 ? 0 : -3;
}

static void report_progress64(const struct AARCH64_SCHED_SAMPLE64 *sample)
{
	arch64_dbg_puts("scheduler: ticks=");
	aarch64_boot_log_hex64((uint32_t) sample->ticks);
	arch64_dbg_puts(" switches=");
	aarch64_boot_log_hex64((uint32_t) sample->switches);
	arch64_dbg_puts(" main=");
	aarch64_boot_log_hex64((uint32_t) sample->main);
	arch64_dbg_puts(" worker=");
	aarch64_boot_log_hex64((uint32_t) sample->worker);
	arch64_dbg_puts("\n");
}

/* Run in the main task with IRQs enabled. A stuck timer cannot advance a
 * tick-based timeout, so use the free-running physical counter instead.
 */
int aarch64_boot_smoke_scheduler64(void)
{
	struct POLL_DEADLINE64 deadline;
	struct AARCH64_SCHED_SAMPLE64 first = { 0 }, now = { 0 };
	uint64_t frequency = aarch64_boot_frequency64();
	uint32_t interval = aarch64_timer_interval64();
	int fp = 0;

	arch64_dbg_puts("CNTP: PPI=");
	aarch64_boot_log_hex64(AARCH64_TIMER_PPI64);
	arch64_dbg_puts(" CNTFRQ=");
	aarch64_boot_log_hex64((uint32_t) frequency);
	arch64_dbg_puts(" TVAL=");
	aarch64_boot_log_hex64(interval);
	arch64_dbg_puts("\n");
	if (!interval || interval != frequency / AARCH64_TIMER_HZ64 ||
		(aarch64_timer_control64() & 3U) != 1 ||
		poll_deadline_init64(&deadline, aarch64_boot_counter64(), frequency, 5, 1)) {
		aarch64_poll_fail64("CNTP", "setup", "CNTP_CTL_EL0", 0,
			aarch64_timer_control64(), -22);
		return -22;
	}
	while (!poll_deadline_expired64(&deadline, aarch64_boot_counter64())) {
		if (now.ticks == arch64_timer_ticks()) {
			aarch64_boot_relax64();
			continue;
		}
		arch64_scheduler_main_beat();
		if (!fp) {
			uint64_t irq = arch64_irq_save();

			fp = arch64_fp_context_self_test();
			arch64_irq_restore(irq);
			if (fp < 0) {
				arch64_dbg_puts("FP/SIMD: context self-test failed\n");
				return -5;
			}
		}
		aarch64_scheduler_sample64(&now);
		if (!first.ticks) {
			if (now.ticks >= AARCH64_TIMER_HZ64 / 2 && arch64_scheduler_healthy()) {
				first = now;
				report_progress64(&first);
			}
			continue;
		}
		if (fp && now.ticks - first.ticks >= AARCH64_TIMER_HZ64 / 2 &&
			now.main > first.main && now.worker > first.worker &&
			now.switches > first.switches) {
			if (task_validate64() || memman64_validate(&memman64)) { return -5; }
			report_progress64(&now);
			arch64_dbg_puts("FP/SIMD: a=");
			aarch64_boot_log_hex64((uint32_t) now.fp_a);
			arch64_dbg_puts(" b=");
			aarch64_boot_log_hex64((uint32_t) now.fp_b);
			arch64_dbg_puts(" PASS\n");
			return 0;
		}
	}
	report_progress64(&now);
	aarch64_poll_fail64("CNTP", "preemption", "CNTP_CTL_EL0", 0,
		aarch64_timer_control64(), -110);
	return -110;
}
