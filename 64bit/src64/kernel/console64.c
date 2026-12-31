/* Console slot, boot initialization and task lifecycle. */
#include "console_internal64.h"
#include "gui_internal64.h"
#include <arch/platform64.h>
#include <bootinfo64.h>
#include <gui64.h>
#include <kstring64.h>
#include <memory64.h>
#include <mtask64.h>
#include <process64.h>
#include <sheet64.h>
#include <tty64.h>
#include <unix_wait64.h>

/* Slot 0 is reused after all consoles finish teardown; slot_state also
 * reserves resources retained by incomplete cleanup.
 */
static struct CONSOLE64 console_table[CONSOLE64_MAX];
static struct CONSOLE64 *console_active = &console_table[0];

struct CONSOLE64 *console_self64(void)
{
	struct TASK64 *task = task_now64();

	int32_t i;

	if (task != NULL) {
		for (i = 0; i < CONSOLE64_MAX; i++) {
			if (console_table[i].task == task) {
				return &console_table[i];
			}
		}
	}
	return console_active;
}

struct CONSOLE64 *console64_active(void)
{
	return console_active;
}

static int console64_init_with_sheet(const struct BOOTINFO64 *boot_info,
	struct SHEET64 *sht, int windowed)
{
	struct CONSOLE64 *con = console_active;

	if (windowed && (!boot_info || !sht)) { return -22; }
	con->slot_state = CONSOLE64_LIVE;
	con->vram = (uint8_t *) boot_info->vram;
	con->width = boot_info->scrnx != 0 ? boot_info->scrnx : 800;
	con->height = boot_info->scrny != 0 ? boot_info->scrny : 600;
	con->stride = boot_info->bytes_per_scanline != 0 ?
		boot_info->bytes_per_scanline : con->width;
	con->vram_size = (size_t) con->stride * con->height;
	con->cursor_x = 0;
	con->cursor_y = 0;
	con->input_len = 0;
	con->lang_hangul = 1;
	con->color_fg = CONSOLE64_FG_DEFAULT;
	con->color_bg = CONSOLE64_BG_DEFAULT;
	con->caret_focused = 1;
	hangul64_init(&con->composing);
	if (sht != NULL) {
		gui64_bind_console(sht, con);
		if (windowed) {
			/* Switching sheets clears the console. Finish before the first
			 * message and before init can observe the terminal size.
			 */
			int error = gui_toggle_window_checked64();

			if (error) {
				gui64_bind_console(sht, NULL);
				*con = (struct CONSOLE64) { 0 };
				return error;
			}
		} else {
			struct SURFACE64 surface = sheet64_surface(sht);

			console64_attach_sheet(con, sht, 0, 0,
				(uint16_t) surface.width, (uint16_t) surface.height);
		}
	} else {
		console_clear_screen64(con);
	}
#ifdef __aarch64__
	console64_message(MESSAGE_CONSOLE_A6464);
#else
	console64_message(MESSAGE_CONSOLE_X8664);
#endif
	console64_message(MESSAGE_INPUT_HINT64);
#ifdef MOWKOW64_TEST_CONSOLE
	console_prompt64(con);
#endif
	return 0;
}

int console64_init_window64(const struct BOOTINFO64 *boot_info, struct SHEET64 *sheet)
{
	return console64_init_with_sheet(boot_info, sheet, 1);
}

void console64_init(const struct BOOTINFO64 *boot_info)
{
	/* 컴포지터가 뜨면 콘솔은 전체 화면 창 하나가 된다 (로드맵 decision 3b).
	   실패하면 지금까지처럼 LFB에 직접 그린다. */
	(void) console64_init_with_sheet(boot_info, gui64_init(boot_info), 0);
}

void console64_init_on_sheet(const struct BOOTINFO64 *boot_info,
	struct SHEET64 *sheet)
{
	(void) console64_init_with_sheet(boot_info, sheet, 0);
}

static void console_task_main64(void)
{
	struct CONSOLE64 *con = console_self64();
#ifndef MOWKOW64_TEST_CONSOLE
	int failures = 0;
#endif

	for (;;) {
		/* All process resources are detached before publishing close_ready. */
		if (con->close_requested != 0) {
			uint64_t irq_state;

			if (con->close_ready == 0) {
				console64_message_con(con, MESSAGE_CONSOLE_CLOSE64);
			}
			irq_state = platform_irq_save64();
			con->close_ready = 1;
			(void) task_sleep64(task_now64());
			platform_irq_restore64(irq_state);
			/* A spurious wake must never resume command execution after ready. */
			continue;
		}
#ifdef MOWKOW64_TEST_CONSOLE
		console64_process_key(con, console_wait_key64(con));
#else
		uint64_t start = unix_ticks64();
		int status = process64_launch_init64(con);

		if (con->close_requested) { continue; }
		/* Missing login or shell must not cause unlimited rapid restarts. */
		if (status == 0 || unix_ticks64() - start >= 100) { failures = 0; }
		if (status < 0 || (status > 0 && ++failures >= 3)) {
			failures = 0;
			console64_message_con(con, MESSAGE_INIT_FAILED64);
			(void) console_wait_key64(con);
		} else if (con != console64_active()) {
			console64_request_close(con);
		}
#endif
	}
}

static void console_input_task_main64(void)
{
	struct CONSOLE64 *con = console_self64();

	for (;;) {
		console64_process_input_key(con, console_wait_key64(con));
	}
}

int console64_close_requested(const struct CONSOLE64 *con)
{
	uint64_t irq = platform_irq_save64();
	int closing = con != NULL && con->close_requested;

	platform_irq_restore64(irq);
	return closing;
}

void console64_request_close(struct CONSOLE64 *con)
{
	uint64_t irq_state = platform_irq_save64();

	/* UNIX programs get a hangup and time to act on it; asking again does not
	 * wait. Whatever still belongs to the window then ends with it.
	 */
	if (con != NULL && con->tty != NULL && !con->hangup) {
		con->hangup = 1;
		con->hangup_start = unix_ticks64();
		tty64_hangup(con->tty);
	} else if (con != NULL && con->task != NULL && con->close_requested == 0) {
		con->close_requested = 1;
		/* Keep the full-FIFO overrun visible, but do not lose the close wake. */
		if (console64_post_input_key(con, 0) != 0) {
			(void) task_run64(con->task, -1, 0);
		}
	}
	platform_irq_restore64(irq_state);
}

void console64_reap_closed(void)
{
	uint64_t irq_state;
	int process_busy[CONSOLE64_MAX];

	/* Process frees happen outside the GUI transaction. A failed free keeps
	 * the console reserved too, including after a failed ELF preparation.
	 */
	for (uint32_t i = 0; i < CONSOLE64_MAX; i++) {
		process_busy[i] = process64_reap_console64(&console_table[i]);
	}
	irq_state = platform_irq_save64();
	for (uint32_t i = 0; i < CONSOLE64_MAX; i++) {
		if (console_table[i].hangup && !console_table[i].close_requested &&
			unix_ticks64() - console_table[i].hangup_start >= CONSOLE64_HANGUP_TICKS) {
			console64_request_close(&console_table[i]);
		}
	}
	(void) gui_reclaim64();
	for (uint32_t i = 0; i < CONSOLE64_MAX; i++) {
		struct CONSOLE64 *con = &console_table[i];

		if (con->close_ready == 0 || process_busy[i] != 0) { continue; }
		/* Keep ready set until successful teardown so failures retry next tick. */
		if (gui_has_console64(con)) {
			(void) gui_close_console_checked64(con);
		} else {
			console64_destroy(con);
		}
	}
	gui_update_status64();
	platform_irq_restore64(irq_state);
}

void console64_cursor_update(uint64_t ticks)
{
	for (uint32_t i = 0; i < CONSOLE64_MAX; i++) {
		console_cursor_tick64(&console_table[i], ticks);
	}
}

struct CONSOLE64 *console64_create(void)
{
	struct CONSOLE64 *con = NULL;
	uint64_t irq_state = platform_irq_save64();
	int32_t first_slot = 0;

	for (int32_t slot = 1; slot < CONSOLE64_MAX; slot++) {
		if (console_table[slot].slot_state != CONSOLE64_FREE) {
			first_slot = 1;
			break;
		}
	}
	for (int32_t slot = first_slot; slot < CONSOLE64_MAX; slot++) {
		if (console_table[slot].slot_state == CONSOLE64_FREE) {
			con = &console_table[slot];
			break;
		}
	}
	if (con == NULL) { goto out; }
	*con = (struct CONSOLE64) {
		.slot_state = CONSOLE64_RESERVED, .lang_hangul = 1,
		.color_fg = CONSOLE64_FG_DEFAULT, .color_bg = CONSOLE64_BG_DEFAULT
	};
	hangul64_init(&con->composing);
	if (gui_prepare_console64(con, "터미널") != 0 || console64_start_task(con) != 0) {
		con->close_ready = 1;
		if (gui_has_console64(con)) {
			(void) gui_close_console_checked64(con);
		} else if (console_stop_checked64(con) == 0) {
			console_finish_destroy64(con);
		}
		con = NULL;
		goto out;
	}
	gui_publish_console64(con);
#ifdef MOWKOW64_TEST_CONSOLE
	console_prompt64(con);
#endif
out:
	platform_irq_restore64(irq_state);
	return con;
}

/* Failure before task removal preserves the live task. If task_kill stopped
 * the task but its stack free failed, keep that allocation until retry.
 */
int console_stop_checked64(struct CONSOLE64 *con)
{
	uintptr_t stack;
	size_t size;
	int status;
	enum CONSOLE_SLOT_STATE64 old_state;

	if (con == NULL) { return -22; }
	if (con->render_users != 0 || process64_console_busy64(con)) { return -16; }
	if (con->pending_stack != 0) {
		status = memman64_free_4k(&memman64, con->pending_stack, con->pending_stack_size);
		if (status != 0) { return status; }
		con->pending_stack = 0;
		con->pending_stack_size = 0;
	}
	if (con->task == NULL) { console_cursor_detach64(con); return 0; }
	stack = con->task->stack_base;
	size = con->task->stack_size;
	old_state = con->slot_state;
	con->slot_state = CONSOLE64_CLOSING;
	status = task_kill64(con->task);
	if (status != 0 && con->task->flags != TASK64_FLAGS_UNUSED) {
		con->slot_state = old_state;
		return status;
	}
	con->task = NULL;
	con->keys.task = NULL;
	console_cursor_detach64(con);
	if (status != 0 && stack != 0) {
		con->pending_stack = stack;
		con->pending_stack_size = size;
		return status;
	}
	return 0;
}

void console_finish_destroy64(struct CONSOLE64 *con)
{
	if (con != NULL && con->task == NULL && con->pending_stack == 0) {
		*con = (struct CONSOLE64) { 0 };
	}
}

void console64_destroy(struct CONSOLE64 *con)
{
	uint64_t irq_state = platform_irq_save64();

	if (con != NULL) {
		if (gui_has_console64(con)) {
			(void) gui_close_console_checked64(con);
		} else if (console_stop_checked64(con) == 0) {
			console_finish_destroy64(con);
		}
	}
	platform_irq_restore64(irq_state);
}

/* Unbound stack ownership stays here until task_set_entry succeeds. */
static int console_start_task64(struct CONSOLE64 *con, void (*entry)(void))
{
	uintptr_t stack = 0;
	uint64_t irq_state = platform_irq_save64();
	struct FIFO64 old_keys;
	enum CONSOLE_SLOT_STATE64 old_state;
	int old_ready;
	int status = -22;

	if (con == NULL || con->task != NULL || con->slot_state == CONSOLE64_CLOSING) {
		goto out;
	}
	old_keys = con->keys;
	old_state = con->slot_state;
	old_ready = con->close_ready;
	con->task = task_alloc64();
	if (con->task == NULL) { status = -12; goto out; }
	stack = memman64_alloc_4k(&memman64, CONSOLE64_STACK_SIZE);
	if (stack == 0) { status = -12; goto fail; }
	status = fifo64_init(&con->keys, CONSOLE64_KEY_BUF, con->key_buf, con->task);
	if (status != 0) { goto fail; }
	status = task_set_entry64(con->task, entry, stack, CONSOLE64_STACK_SIZE);
	if (status != 0) { goto fail; }
	stack = 0; /* The task now owns the stack. */
	status = task_run64(con->task, 0, 2);
	if (status != 0) { goto fail; }
	con->slot_state = CONSOLE64_LIVE;
	goto out;
fail:
	con->slot_state = CONSOLE64_CLOSING;
	con->pending_stack = stack;
	con->pending_stack_size = stack != 0 ? CONSOLE64_STACK_SIZE : 0;
	con->close_ready = 1;
	(void) console_stop_checked64(con);
	con->keys = old_keys;
	if (con->task == NULL && con->pending_stack == 0) {
		con->slot_state = old_state;
		con->close_ready = old_ready;
	}
out:
	platform_irq_restore64(irq_state);
	return status;
}

int console64_start_task(struct CONSOLE64 *con)
{
	return console_start_task64(con, console_task_main64) == 0 ? 0 : -1;
}

int console64_start_input_task(struct CONSOLE64 *con)
{
	return console_start_task64(con, console_input_task_main64) == 0 ? 0 : -1;
}
