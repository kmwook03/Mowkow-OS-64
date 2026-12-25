/* One VM per exec. Canonical TTY editing also keeps Hangul preedit out of
 * the source and makes input() work on a redirected descriptor.
 */
#include "lib.h"
#include "py/builtin.h"
#include "py/compile.h"
#include "py/cstack.h"
#include "py/gc.h"
#include "py/mperrno.h"
#include "py/mphal.h"
#include "py/repl.h"
#include "py/runtime.h"
#include "shared/runtime/gchelper.h"
#include <string.h>

#define HEAP_BYTES (4U * 1024 * 1024)
static volatile int interrupted;

static void interrupt(int signal)
{
	(void) signal;
	interrupted = 1;
}

void python_check_interrupt(void)
{
	if (interrupted) {
		interrupted = 0;
		mp_raise_type(&mp_type_KeyboardInterrupt);
	}
}

void gc_collect(void)
{
	gc_collect_start();
	gc_helper_collect_regs_and_stack();
	gc_collect_end();
}

void nlr_jump_fail(void *exception)
{
	(void) exception;
	(void) put(2, "파이썬: 예외를 처리할 수 없습니다.\n");
	quit(1);
}

mp_uint_t mp_hal_ticks_ms(void)
{
	struct UNIX_TIMESPEC64 time;

	if (call(UNIX64_SYS_CLOCK_GET, ADDRESS(&time), UNIX64_CLOCK_MONOTONIC, 0, 0) < 0) {
		mp_raise_OSError(MP_EIO);
	}
	return (mp_uint_t) time.seconds * 1000 + (mp_uint_t) time.nanoseconds / 1000000;
}

void mp_hal_delay_ms(mp_uint_t ms)
{
	mp_uint_t start = mp_hal_ticks_ms(), elapsed = 0;

	python_check_interrupt();

	while (elapsed < ms) {
		mp_uint_t left = ms - elapsed;
		int64_t result = call(UNIX64_SYS_POLL, 0, 0, left > INT32_MAX ? INT32_MAX : left, 0);

		python_check_interrupt();
		if (result < 0 && result != -MP_EINTR) { mp_raise_OSError((int) -result); }
		elapsed = mp_hal_ticks_ms() - start;
	}
}

mp_uint_t mp_hal_stdout_tx_strn(const char *text, size_t size)
{
	int64_t error = put_bytes(1, text, size);

	if (error) { mp_raise_OSError((int) -error); }
	return size;
}

void mp_hal_stdout_tx_strn_cooked(const char *text, size_t size)
{
	(void) mp_hal_stdout_tx_strn(text, size);
}

void mp_hal_stdout_tx_str(const char *text)
{
	(void) mp_hal_stdout_tx_strn(text, strlen(text));
}

int python_readline(vstr_t *line, const char *prompt)
{
	unsigned char ch;

	mp_hal_stdout_tx_str(prompt);
	for (;;) {
		python_check_interrupt();
		int64_t count = call(UNIX64_SYS_READ, 0, ADDRESS(&ch), 1, 0);

		if (count == -MP_EINTR) { continue; }
		if (count < 0) { mp_raise_OSError((int) -count); }
		if (!count) { return 4; }
		if (ch == '\n') { return 0; }
		vstr_add_byte(line, ch);
	}
}

static void compile_run(mp_lexer_t *lexer, int repl)
{
	qstr source = lexer->source_name;

	if (!repl) { mp_store_global(MP_QSTR___file__, MP_OBJ_NEW_QSTR(source)); }
	mp_parse_tree_t tree = mp_parse(lexer, repl ? MP_PARSE_SINGLE_INPUT : MP_PARSE_FILE_INPUT);

	mp_call_function_0(mp_compile(&tree, source, repl));
}

static mp_obj_t ticks_ms(void)
{
	return mp_obj_new_int_from_uint(mp_hal_ticks_ms());
}
static MP_DEFINE_CONST_FUN_OBJ_0(ticks_ms_obj, ticks_ms);

static mp_obj_t sleep_ms(mp_obj_t period)
{
	mp_int_t ms = mp_obj_get_int(period);

	if (ms < 0) { mp_raise_ValueError(MP_ERROR_TEXT("음수 시간")); }
	mp_hal_delay_ms((mp_uint_t) ms);
	return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(sleep_ms_obj, sleep_ms);

static mp_obj_t wall_time(void)
{
	struct UNIX_TIMESPEC64 time;

	if (call(UNIX64_SYS_CLOCK_GET, ADDRESS(&time), UNIX64_CLOCK_REALTIME, 0, 0) < 0) {
		mp_raise_OSError(MP_EIO);
	}
	return mp_obj_new_int(time.seconds);
}
static MP_DEFINE_CONST_FUN_OBJ_0(wall_time_obj, wall_time);

static const mp_rom_map_elem_t time_table[] = {
	{MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR_time)},
	{MP_ROM_QSTR(MP_QSTR_ticks_ms), MP_ROM_PTR(&ticks_ms_obj)},
	{MP_ROM_QSTR(MP_QSTR_sleep_ms), MP_ROM_PTR(&sleep_ms_obj)},
	{MP_ROM_QSTR(MP_QSTR_time), MP_ROM_PTR(&wall_time_obj)},
};
static MP_DEFINE_CONST_DICT(time_dict, time_table);
const mp_obj_module_t python_time = {
	.base = {&mp_type_module}, .globals = (mp_obj_dict_t *) &time_dict,
};
MP_REGISTER_MODULE(MP_QSTR_time, python_time);

/* Show location and type without the upstream English traceback.
 * Keep diagnostics on stderr even when a pipeline consumes stdout.
 */
static int report(mp_obj_t exception)
{
	mp_int_t status = 0;

	if (mp_obj_exception_match(exception, MP_OBJ_FROM_PTR(&mp_type_SystemExit))) {
		mp_obj_t value = mp_obj_exception_get_value(exception);

		if (value != mp_const_none && !mp_obj_get_int_maybe(value, &status)) { return 1; }
		return (int) (status & 255);
	}
	size_t count, *frames;

	mp_obj_exception_get_traceback(exception, &count, &frames);
	(void) put(2, "파이썬: ");
	if (count >= 3 && frames[0] != MP_QSTR__lt_stdin_gt_ && frames[0] != MP_QSTR__lt_string_gt_) {
		char digits[21];

		(void) put(2, qstr_str((qstr) frames[0]));
		(void) put(2, " ");
		(void) decimal(digits, frames[1]);
		(void) put(2, digits);
		(void) put(2, "행: ");
	}
	(void) put(2, qstr_str(mp_obj_get_type(exception)->name));
	(void) put(2, "\n");
	return mp_obj_is_type(exception, &mp_type_KeyboardInterrupt) ? 130 : 1;
}

static int repl_line(void)
{
	nlr_buf_t nlr;
	vstr_t line;

	if (nlr_push(&nlr)) {
		mp_obj_t exc = MP_OBJ_FROM_PTR(nlr.ret_val);
		int status = report(exc);

		return mp_obj_is_type(exc, &mp_type_SystemExit) ? status : -1;
	}
	vstr_init(&line, 64);
	if (python_readline(&line, ">>> ") == 4 && !line.len) {
		nlr_pop();
		return 0;
	}
	while (mp_repl_continue_with_input(vstr_null_terminated_str(&line))) {
		vstr_add_byte(&line, '\n');
		size_t before = line.len;

		if (python_readline(&line, "... ") == 4 || line.len == before) { break; }
	}
	if (line.len) {
		compile_run(mp_lexer_new_from_str_len(MP_QSTR__lt_stdin_gt_, line.buf, line.len, 0), 1);
	}
	vstr_clear(&line);
	nlr_pop();
	return -1;
}

static int __attribute__((noinline)) execute(int argc, char **argv)
{
	int command = argc > 1 && equal(argv[1], "-c");
	int input = argc == 1 || equal(argv[1], "-");

	if (command && argc < 3) {
		(void) put(2, "사용법: 파이썬 [파일 | - | -c 코드] [인자 ...]\n");
		return 2;
	}
	for (int i = 1; i < argc; i++) {
		if (command && i == 2) { continue; }
		mp_obj_list_append(mp_sys_argv, mp_obj_new_str(argv[i], strlen(argv[i])));
	}
	handle(UNIX64_SIGINT, (uintptr_t) interrupt);
	if (argc == 1 && call(UNIX64_SYS_ISATTY, 0, 0, 0, 0) == 0) {
		int status;

		(void) put(1, "마이크로파이썬입니다. Ctrl-D로 나갑니다.\n");
		do { status = repl_line(); } while (status < 0);
		(void) put(1, "\n");
		return status;
	}
	if (command) {
		compile_run(mp_lexer_new_from_str_len(MP_QSTR__lt_string_gt_, argv[2],
			strlen(argv[2]), 0), 0);
	} else if (input) {
		vstr_t source;
		char buffer[1024];

		vstr_init(&source, sizeof(buffer));
		for (;;) {
			int64_t count = call(UNIX64_SYS_READ, 0, ADDRESS(buffer), sizeof(buffer), 0);

			python_check_interrupt();
			if (count == -MP_EINTR) { continue; }
			if (count < 0) { mp_raise_OSError((int) -count); }
			if (count == 0) { break; }
			vstr_add_strn(&source, buffer, (size_t) count);
		}
		compile_run(mp_lexer_new_from_str_len(MP_QSTR__lt_stdin_gt_, source.buf, source.len, 0), 0);
	} else {
		const char *base = argv[1];

		for (const char *p = base; *p; p++) {
			if (*p == '/') { base = p + 1; }
		}
		if (base != argv[1]) {
			size_t size = (size_t) (base - argv[1]);

			mp_obj_list_store(mp_sys_path, MP_OBJ_NEW_SMALL_INT(0),
				mp_obj_new_str(argv[1], size > 1 ? size - 1 : size));
		}
		compile_run(mp_lexer_new_from_file(qstr_from_str(argv[1])), 0);
	}
	return 0;
}

int main(int argc, char **argv, char **envp)
{
	nlr_buf_t nlr;
	int64_t heap = call(UNIX64_SYS_ANON_ALLOC, HEAP_BYTES, 0, 0, 0);
	volatile int ready = 0;
	int result;

	(void) envp;
	if (heap < 0) {
		complain("파이썬", "메모리", heap);
		return 1;
	}
	/* Leave room in the 1 MiB user stack for argv and signal frames.
	 * Keep all execution roots in a callee below the collector's anchor.
	 */
	mp_cstack_init_with_sp_here(768 * 1024);
	if (nlr_push(&nlr)) {
		if (!ready) {
			(void) put(2, "파이썬을 시작할 수 없습니다.\n");
			return 1;
		}
		return report(MP_OBJ_FROM_PTR(nlr.ret_val));
	}
	gc_init((void *) (uintptr_t) heap, (void *) ((uintptr_t) heap + HEAP_BYTES));
	mp_init();
	ready = 1;
	result = execute(argc, argv);
	nlr_pop();
	return result;
}
