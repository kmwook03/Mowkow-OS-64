/* File objects own one descriptor until close, finalization or process exit.
 * The interpreter's source snapshots close theirs before compiling.
 */
#include "lib.h"
#include "py/builtin.h"
#include "py/lexer.h"
#include "py/mperrno.h"
#include "py/runtime.h"
#include "py/stream.h"
#include <string.h>

struct python_file {
	mp_obj_base_t base;
	int64_t fd;
};

static mp_uint_t result_count(int64_t result, int *error)
{
	if (result >= 0) { return (mp_uint_t) result; }
	if (result == -MP_EINTR) { python_check_interrupt(); }
	*error = (int) -result;
	return MP_STREAM_ERROR;
}

static mp_uint_t file_read(mp_obj_t obj, void *buf, mp_uint_t size, int *error)
{
	struct python_file *file = MP_OBJ_TO_PTR(obj);

	python_check_interrupt();
	return result_count(call(UNIX64_SYS_READ, file->fd, ADDRESS(buf), size, 0), error);
}

static mp_uint_t file_write(mp_obj_t obj, const void *buf, mp_uint_t size, int *error)
{
	struct python_file *file = MP_OBJ_TO_PTR(obj);

	python_check_interrupt();
	return result_count(call(UNIX64_SYS_WRITE, file->fd, ADDRESS(buf), size, 0), error);
}

static mp_uint_t file_control(mp_obj_t obj, mp_uint_t request, uintptr_t value, int *error)
{
	struct python_file *file = MP_OBJ_TO_PTR(obj);
	int64_t fd = file->fd;

	if (request == MP_STREAM_CLOSE) {
		file->fd = -1;
		return fd < 0 ? 0 : result_count(call(UNIX64_SYS_CLOSE, fd, 0, 0, 0), error);
	}
	if (fd < 0) { return result_count(-MP_EBADF, error); }
	if (request == MP_STREAM_GET_FILENO) { return (mp_uint_t) fd; }
	if (request == MP_STREAM_FLUSH) { return 0; } /* No userspace buffers. */
	if (request == MP_STREAM_SEEK) {
		struct mp_stream_seek_t *seek = (void *) value;
		int64_t pos = call(UNIX64_SYS_SEEK, fd, seek->offset, seek->whence, 0);

		if (pos < 0) { return result_count(pos, error); }
		seek->offset = (mp_off_t) pos;
		return 0;
	}
	return result_count(-MP_EINVAL, error);
}

static const mp_rom_map_elem_t methods_table[] = {
	{MP_ROM_QSTR(MP_QSTR_read), MP_ROM_PTR(&mp_stream_read_obj)},
	{MP_ROM_QSTR(MP_QSTR_readline), MP_ROM_PTR(&mp_stream_unbuffered_readline_obj)},
	{MP_ROM_QSTR(MP_QSTR_readlines), MP_ROM_PTR(&mp_stream_unbuffered_readlines_obj)},
	{MP_ROM_QSTR(MP_QSTR_readinto), MP_ROM_PTR(&mp_stream_readinto_obj)},
	{MP_ROM_QSTR(MP_QSTR_write), MP_ROM_PTR(&mp_stream_write_obj)},
	{MP_ROM_QSTR(MP_QSTR_seek), MP_ROM_PTR(&mp_stream_seek_obj)},
	{MP_ROM_QSTR(MP_QSTR_tell), MP_ROM_PTR(&mp_stream_tell_obj)},
	{MP_ROM_QSTR(MP_QSTR_flush), MP_ROM_PTR(&mp_stream_flush_obj)},
	{MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&mp_stream_close_obj)},
	{MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&mp_stream_close_obj)},
	{MP_ROM_QSTR(MP_QSTR___enter__), MP_ROM_PTR(&mp_identity_obj)},
	{MP_ROM_QSTR(MP_QSTR___exit__), MP_ROM_PTR(&mp_stream___exit___obj)},
};
static MP_DEFINE_CONST_DICT(methods, methods_table);

static const mp_stream_p_t text_stream = {
	.read = file_read, .write = file_write, .ioctl = file_control, .is_text = 1,
};
static const mp_stream_p_t byte_stream = {
	.read = file_read, .write = file_write, .ioctl = file_control,
};
static MP_DEFINE_CONST_OBJ_TYPE(text_file, MP_QSTR_TextIOWrapper, MP_TYPE_FLAG_ITER_IS_STREAM,
	protocol, &text_stream, locals_dict, &methods);
static MP_DEFINE_CONST_OBJ_TYPE(byte_file, MP_QSTR_FileIO, MP_TYPE_FLAG_ITER_IS_STREAM,
	protocol, &byte_stream, locals_dict, &methods);

struct python_file mp_sys_stdin_obj = {{&text_file}, 0};
struct python_file mp_sys_stdout_obj = {{&text_file}, 1};
struct python_file mp_sys_stderr_obj = {{&text_file}, 2};

static const char *checked_string(mp_obj_t obj)
{
	size_t size;
	if (!mp_obj_is_str(obj)) { mp_raise_TypeError(MP_ERROR_TEXT("문자열이 필요합니다")); }
	const char *text = mp_obj_str_get_data(obj, &size);

	if (strlen(text) != size) { mp_raise_ValueError(MP_ERROR_TEXT("잘못된 문자열")); }
	return text;
}

mp_obj_t mp_builtin_open(size_t n_args, const mp_obj_t *args, mp_map_t *kwargs)
{
	static const mp_arg_t allowed[] = {
		{MP_QSTR_file, MP_ARG_REQUIRED | MP_ARG_OBJ, {.u_obj = MP_OBJ_NULL}},
		{MP_QSTR_mode, MP_ARG_OBJ, {.u_obj = MP_OBJ_NEW_QSTR(MP_QSTR_r)}},
	};
	mp_arg_val_t values[2];
	int binary = 0, text = 0, plus = 0;
	char action = 0;
	unsigned int flags = 0;

	mp_arg_parse_all(n_args, args, kwargs, 2, allowed, values);
	const char *path = checked_string(values[0].u_obj);
	const char *mode = checked_string(values[1].u_obj);

	for (; *mode; mode++) {
		if (*mode == 'b' && !binary && !text) { binary = 1; }
		else if (*mode == 't' && !binary && !text) { text = 1; }
		else if (*mode == '+' && !plus) { plus = 1; }
		else if (strchr("rwax", *mode) && !action) { action = *mode; }
		else { mp_raise_ValueError(MP_ERROR_TEXT("잘못된 파일 모드")); }
	}
	if (!action) { mp_raise_ValueError(MP_ERROR_TEXT("파일 모드가 없습니다")); }
	if (plus) { flags |= UNIX64_OPEN_RDWR; }
	else if (action != 'r') { flags |= UNIX64_OPEN_WRONLY; }
	if (action != 'r') { flags |= UNIX64_OPEN_CREAT; }
	if (action == 'w') { flags |= UNIX64_OPEN_TRUNC; }
	if (action == 'a') { flags |= UNIX64_OPEN_APPEND; }
	if (action == 'x') { flags |= UNIX64_OPEN_EXCL; }
	struct python_file *file = mp_obj_malloc_with_finaliser(struct python_file,
		binary ? &byte_file : &text_file);

	file->fd = call(UNIX64_SYS_OPEN, ADDRESS(path), flags, 0, 0);
	if (file->fd < 0) { mp_raise_OSError((int) -file->fd); }
	return MP_OBJ_FROM_PTR(file);
}
MP_DEFINE_CONST_FUN_OBJ_KW(mp_builtin_open_obj, 1, mp_builtin_open);

mp_import_stat_t mp_import_stat(const char *path)
{
	struct UNIX_STAT64 info;
	int64_t status = call(UNIX64_SYS_STAT, ADDRESS(path), ADDRESS(&info), 0, 0);

	if (status == -MP_ENOENT || status == -MP_ENOTDIR) { return MP_IMPORT_STAT_NO_EXIST; }
	if (status < 0) { mp_raise_OSError((int) -status); }
	if ((info.mode & UNIX64_S_IFMT) == UNIX64_S_IFDIR) { return MP_IMPORT_STAT_DIR; }
	return (info.mode & UNIX64_S_IFMT) == UNIX64_S_IFREG ?
		MP_IMPORT_STAT_FILE : MP_IMPORT_STAT_NO_EXIST;
}

mp_lexer_t *mp_lexer_new_from_file(qstr filename)
{
	struct UNIX_STAT64 info;
	int64_t fd = call(UNIX64_SYS_OPEN, ADDRESS(qstr_str(filename)), 0, 0, 0);
	size_t done = 0;
	char *bytes = NULL;

	if (fd < 0) { mp_raise_OSError((int) -fd); }
	int64_t error = call(UNIX64_SYS_FSTAT, fd, ADDRESS(&info), 0, 0);

	if (!error && (info.mode & UNIX64_S_IFMT) != UNIX64_S_IFREG) { error = -MP_EINVAL; }
	if (!error && (info.size < 0 || info.size > 4 * 1024 * 1024)) { error = -MP_ENOMEM; }
	size_t size = error ? 0 : (size_t) info.size;

	/* A non-raising allocation lets every error release the descriptor. */
	if (!error) {
		bytes = m_new_maybe(char, size ? size : 1);
		if (!bytes) { error = -MP_ENOMEM; }
	}
	while (!error && done < size) {
		size_t left = size - done;
		int64_t count = call(UNIX64_SYS_READ, fd, ADDRESS(bytes + done),
			left > 16384 ? 16384 : left, 0);

		if (count <= 0) { error = count ? count : -MP_EIO; }
		else { done += (size_t) count; }
	}
	int64_t close_error = call(UNIX64_SYS_CLOSE, fd, 0, 0, 0);

	python_check_interrupt();
	if (error || close_error) {
		if (bytes) { m_del(char, bytes, size ? size : 1); }
		mp_raise_OSError((int) -(error ? error : close_error));
	}
	return mp_lexer_new_from_str_len(filename, bytes, size, size ? size : 1);
}
