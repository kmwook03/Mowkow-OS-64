/* Shared AArch64 boot stages. Each board orders these around its own probes. */
#include <arch/arch64.h>
#include <arch/aarch64_boot64.h>
#include <bootinfo64.h>
#include <console64.h>
#include <fd64.h>
#include <gui64.h>
#include <hangul64.h>
#include <memory64.h>
#include <net64.h>
#include <sheet64.h>
#include <tty64.h>
#include <vfs64.h>
#include <window64.h>

/* Kernel-lifetime storage shared by framebuffer, windows and consoles. */
static uint8_t disk_hangul_font[HANGUL64_FONT_SIZE];
static struct SHEET64 *boot_console_sheet64;
static int root_status64;

static int load_hangul_font64(void)
{
	struct FDHANDLE64 fh;
	size_t loaded;
	size_t n;

	if (fd64_open(&fh, "H04.FNT") == 0 || fh.info.size != HANGUL64_FONT_SIZE) {
		return -1;
	}
	loaded = 0;
	while (loaded < HANGUL64_FONT_SIZE) {
		n = fd64_read(&fh, disk_hangul_font + loaded,
			HANGUL64_FONT_SIZE - loaded);
		if (n == 0) {
			return -1;
		}
		loaded += n;
	}
	return 0;
}

static int init_gui64(const struct BOOTINFO64 *bootinfo)
{
	struct SHEET64 *console_sheet;

	console_sheet = gui64_init(bootinfo);
	if (console_sheet == NULL || console_sheet->buf == NULL ||
			console_sheet->bxsize != bootinfo->scrnx ||
			console_sheet->bysize <= 0 || console_sheet->bysize > bootinfo->scrny) {
		return -1;
	}
	boot_console_sheet64 = console_sheet;
	window64_set_hangul_font(disk_hangul_font);
	return aarch64_boot_smoke_gui64(bootinfo, console_sheet);
}

static int init_console64(const struct BOOTINFO64 *bootinfo, int windowed)
{
	if (boot_console_sheet64 == NULL) {
		return -1;
	}
	console64_set_hangul_font(disk_hangul_font);
	if (windowed) {
		int error = console64_init_window64(bootinfo, boot_console_sheet64);

		if (error) { return error; }
	} else {
		console64_init_on_sheet(bootinfo, boot_console_sheet64);
	}
	/* The GUI has replaced the Pi boot framebuffer and its mount log. */
	if (root_status64 != 0) {
		console64_message(root_status64 == -19 ? MESSAGE_PI5_NO_ROOT64 : MESSAGE_PI5_BAD_ROOT64);
	}
	if (console64_start_task(console64_active()) != 0) {
		return -2;
	}
	return 0;
}

void aarch64_boot_log_hex64(uint32_t value)
{
	static const char digits[] = "0123456789abcdef";
	char text[11];
	int shift;
	int position;

	text[0] = '0';
	text[1] = 'x';
	position = 2;
	for (shift = 28; shift >= 0; shift -= 4) {
		text[position++] = digits[(value >> shift) & 0x0fU];
	}
	text[position] = '\0';
	arch64_dbg_puts(text);
}

void aarch64_boot_scheduler64(void)
{
	int status;

	arch64_irqctl_init();
	/* 태스크 스택도 memman64에서 나오므로 scheduler보다 먼저 한 번만
	   초기화한다. scheduler 뒤에 다시 초기화하면 이미 할당한 스택이
	   free list에 재등록되어 예외 복귀 frame이 파일 데이터에 덮어쓰인다. */
	init_memory64();
	if (memman64_total(&memman64) < MEMMAN64_PAGE_SIZE) {
		arch64_dbg_puts("PANIC: memory init found no usable pages\n");
		arch64_panic_blink(4);
	}
	status = arch64_scheduler_init();
	if (status != 0) {
		arch64_dbg_puts("M3: scheduler init failed, status=");
		aarch64_boot_log_hex64((uint32_t) status);
		arch64_dbg_puts("\n");
		arch64_panic_blink(4);
	}
	arch64_timer_init(NULL);
	arch64_dbg_puts("M3: exceptions + scheduler + high-half paging OK\n");
}

int aarch64_boot_mount64(int require_unix, const uint8_t **font)
{
	int status, ext2;

	status = fd64_init();
	if (status != 0) {
		arch64_dbg_puts("M4a: FAT32 mount failed, status=");
		aarch64_boot_log_hex64((uint32_t) status);
		arch64_dbg_puts("\n");
		if (require_unix) { return status; }
		arch64_panic_blink(7);
	}
	ext2 = vfs_ext2_mount64("/");
	root_status64 = ext2;
	if (ext2 != 0) {
		if (require_unix) {
			arch64_dbg_puts("virt: ext2 root mount failed\n");
			return ext2;
		}
		/* A card without a usable 0x83 slice keeps FAT as "/". */
		arch64_dbg_puts("M4a: ext2 not mounted, FAT is /, status=");
		aarch64_boot_log_hex64((uint32_t) ext2);
		arch64_dbg_puts("\n");
	}
	status = vfs_fat_mount64(ext2 == 0 ? "/boot" : "/");
	if (status != 0) {
		arch64_dbg_puts("M4a: FAT VFS mount failed, status=");
		aarch64_boot_log_hex64((uint32_t) status);
		arch64_dbg_puts("\n");
		if (require_unix) { return status; }
		if (ext2 != 0) { arch64_panic_blink(7); }
	}
	status = vfs_tmpfs_mount64();
	if (status != 0) {
		/* A "/" without a "tmp" directory boots without /tmp. */
		arch64_dbg_puts("M4a: tmpfs not mounted on /tmp, status=");
		aarch64_boot_log_hex64((uint32_t) status);
		arch64_dbg_puts("\n");
		if (require_unix) { return status; }
	}
	status = vfs_devfs_mount64();
	if (status != 0) {
		arch64_dbg_puts("M4a: devices not mounted on /dev, status=");
		aarch64_boot_log_hex64((uint32_t) status);
		arch64_dbg_puts("\n");
		if (require_unix) { return status; }
	}
	/* No driver for this board's Ethernet yet: only loopback. */
	status = net64_init(NULL);
	if (status != 0) {
		arch64_dbg_puts("M4a: no network, status=");
		aarch64_boot_log_hex64((uint32_t) status);
		arch64_dbg_puts("\n");
	}
#if MOWKOW64_BOOT_TESTS
	arch64_dbg_puts("destructive boot tests=enabled\n");
	status = aarch64_boot_smoke_storage64();
	if (status == -2) {
		arch64_dbg_puts("M4b: existing write smoke is corrupt\n");
		if (require_unix) { return -5; }
		arch64_panic_blink(9);
	} else if (status != 0 && status != 1) {
		arch64_dbg_puts("M4b: write smoke failed\n");
		if (require_unix) { return -5; }
		arch64_panic_blink(8);
	}
#endif
	if (load_hangul_font64() != 0) {
		arch64_dbg_puts("M4c: H04.FNT load failed\n");
		if (require_unix) { return -5; }
		arch64_panic_blink(10);
	}
	*font = disk_hangul_font;
	return 0;
}

void aarch64_boot_console64(const struct BOOTINFO64 *bootinfo, int windowed)
{
	int status;

	status = aarch64_boot_smoke_sheet64();
	if (status != 0) {
		arch64_dbg_puts("M7a: 32bpp sheet compositor failed, status=");
		aarch64_boot_log_hex64((uint32_t) status);
		arch64_dbg_puts("\n");
		arch64_panic_blink(32);
	}
	status = aarch64_boot_smoke_framebuffer64(bootinfo);
	if (status != 0) {
		arch64_dbg_puts("M7b/c: live framebuffer sheet failed, status=");
		aarch64_boot_log_hex64((uint32_t) status);
		arch64_dbg_puts("\n");
		arch64_panic_blink(33);
	}
	status = aarch64_boot_smoke_window64(bootinfo, disk_hangul_font);
	if (status != 0) {
		arch64_dbg_puts("M7d: live window sheet failed, status=");
		aarch64_boot_log_hex64((uint32_t) status);
		arch64_dbg_puts("\n");
		arch64_panic_blink(34);
	}
	status = init_gui64(bootinfo);
	if (status != 0) {
		arch64_dbg_puts("M7e: GUI sheet stack failed, status=");
		aarch64_boot_log_hex64((uint32_t) status);
		arch64_dbg_puts("\n");
		arch64_panic_blink(35);
	}
	arch64_timer_set_debug_output(0);
	status = init_console64(bootinfo, windowed);
	if (status != 0) {
		arch64_dbg_puts("M7f/j: console64 init failed, status=");
		aarch64_boot_log_hex64((uint32_t) status);
		arch64_dbg_puts("\n");
		arch64_panic_blink(36);
	}
}

void aarch64_dispatch_key64(uint16_t key)
{
	struct CONSOLE64 *console;
	int status;

	if (gui64_handle_key(key) != 0) { return; }
	console = gui64_focused_console();
	if (console == NULL) { return; }
	status = console64_post_input_key(console, key);
	if (status) {
		/* Preserve the FIFO overrun and service already queued keys. */
		arch64_dbg_puts("AArch64: console key dropped, status=");
		aarch64_boot_log_hex64((uint32_t) status);
		arch64_dbg_puts("\n");
	}
	console64_tty_pump(console);
}
