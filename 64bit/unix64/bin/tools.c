/* Window and system commands, plus basic utilities for the SDK-only image. */
#include "lib.h"

static char buffer[4096];
static uint64_t counts[3];

static int64_t copy_out(const char *bytes, size_t size) { return put_bytes(1, bytes, size); }

/* Lines, words and bytes; a word may span reads. */
static int64_t count_in(const char *bytes, size_t size)
{
	static int inside;

	for (size_t i = 0; i < size; i++) {
		int space = bytes[i] == ' ' || (bytes[i] >= '\t' && bytes[i] <= '\r');

		counts[0] += bytes[i] == '\n';
		counts[1] += !space && !inside;
		inside = !space;
	}
	counts[2] += size;
	return 0;
}

/* Feed each named file, or standard input, to a function. */
static int each(char **argv, int64_t (*use)(const char *, size_t))
{
	int status = 0, named = argv[1] != NULL;

	for (int i = 1; i == 1 || argv[i] != NULL; i++) {
		int64_t fd = 0, count, error = 0;

		if (named) { fd = call(UNIX64_SYS_OPEN, ADDRESS(argv[i]), 0, 0, 0); }
		if (fd >= 0) {
			do {
				count = call(UNIX64_SYS_READ, (uint64_t) fd, ADDRESS(buffer),
					sizeof(buffer), 0);
				if (count > 0) { error = use(buffer, (size_t) count); }
			} while ((count > 0 && error == 0) || count == -4);
			if (error == 0) { error = count; }
			if (named) { (void) call(UNIX64_SYS_CLOSE, (uint64_t) fd, 0, 0, 0); }
		} else { error = fd; }
		if (error != 0) {
			complain(argv[0], named ? argv[i] : "-", error);
			status = 1;
		}
		if (!named) { break; }
	}
	return status;
}

/* The mode is mkdir's; the others take none. */
static int each_path(char **argv, uint64_t operation)
{
	int status = 0;

	for (int i = 1; argv[i] != NULL; i++) {
		int64_t error = call(operation, ADDRESS(argv[i]), 0777, 0, 0);

		if (error != 0) {
			complain(argv[0], argv[i], error);
			status = 1;
		}
	}
	return status;
}

/* One name per line, in the order of the directory. */
static int64_t list_path(const char *path, int all)
{
	struct UNIX_DIRENT64 entry;
	int64_t fd = call(UNIX64_SYS_OPEN, ADDRESS(path), UNIX64_OPEN_DIRECTORY, 0, 0);
	int64_t status;

	if (fd == -20) {
		struct UNIX_STAT64 info;

		status = call(UNIX64_SYS_STAT, ADDRESS(path), ADDRESS(&info), 0, 0);
		if (status == 0) { status = put(1, path); }
		return status == 0 ? put(1, "\n") : status;
	}
	if (fd < 0) { return fd; }
	for (;;) {
		status = call(UNIX64_SYS_READDIR, (uint64_t) fd, ADDRESS(&entry), 0, 0);
		if (status == -4) { continue; }
		if (status <= 0) { break; }
		if (!all && entry.name[0] == '.') { continue; }
		status = put(1, entry.name);
		if (status == 0) { status = put(1, "\n"); }
		if (status != 0) { break; }
	}
	(void) call(UNIX64_SYS_CLOSE, (uint64_t) fd, 0, 0, 0);
	return status;
}

static int list(char **argv)
{
	int all = 0, status = 0, i = 1;

	for (; argv[i] && argv[i][0] == '-' && argv[i][1]; i++) {
		if (equal(argv[i], "--")) { i++; break; }
		if (equal(argv[i], "-a")) { all = 1; }
		else if (!equal(argv[i], "-1")) {
			(void) put(2, "사용법: 목록(ls) [-a] [-1] [--] [경로 ...]\n");
			return 2;
		}
	}
	do {
		const char *path = argv[i] ? argv[i] : ".";
		int64_t error = list_path(path, all);

		if (error != 0) {
			complain(argv[0], path, error);
			status = 1;
		}
	} while (argv[i] && argv[++i]);
	return status;
}

static int run_program(char **argv, char **envp)
{
	char path[4096] = "/bin/";
	const char *program = argv[1];
	int64_t error;

	if (program == NULL || *program == '\0') {
		(void) put(2, "사용법: 실행 프로그램 [인수 ...]\n");
		return 2;
	}
	for (const char *at = program; ; at++) {
		if (*at == '/') { break; }
		if (*at == '\0') {
			size_t size = (size_t) (at - program);

			if (size >= sizeof(path) - 5) {
				complain(argv[0], program, -36);
				return 126;
			}
			memcpy(path + 5, program, size + 1);
			program = path;
			break;
		}
	}
	error = call(UNIX64_SYS_EXECVE, ADDRESS(program), ADDRESS(argv + 1), ADDRESS(envp), 0);
	complain(argv[0], program, error);
	return error == -2 ? 127 : 126;
}

static int system_command(const char *name, uint64_t operation, const char *label)
{
	int64_t result = call(operation, 0, 0, 0, 0);
	char digits[21];

	if (result < 0) {
		complain(name, "실행 실패", result);
		return 1;
	}
	if (label == NULL) { return 0; }
	decimal(digits, (uint64_t) result);
	return put(1, label) != 0 || put(1, digits) != 0 ||
		put(1, operation == UNIX64_SYS_FREE_KIB ? " KiB\n" : "\n") != 0;
}

int main(int argc, char **argv, char **envp)
{
	const char *name = argc > 0 ? argv[0] : "";
	char text[64];
	int status;

	for (const char *at = name; *at != '\0'; at++) {
		if (*at == '/') { name = at + 1; }
	}
	if (named_as(name, "run", "실행")) { return run_program(argv, envp); }
	if (argc == 1) {
		if (named_as(name, "shutdown", "시스템종료")) {
			return system_command(name, UNIX64_SYS_POWEROFF, NULL);
		}
		if (named_as(name, "new", "새창")) {
			return system_command(name, UNIX64_SYS_NEW_WINDOW, NULL);
		}
		if (named_as(name, "mem", "메모리")) {
			return system_command(name, UNIX64_SYS_FREE_KIB, "여유 메모리: ");
		}
		if (named_as(name, "tasks", "태스크")) {
			return system_command(name, UNIX64_SYS_TASK_COUNT, "태스크 수: ");
		}
		if (named_as(name, "clear", "지우기")) { return put(1, "\033[2J\033[H") != 0; }
	}
	if (named_as(name, "ls", "목록")) { return list(argv); }
	if (named_as(name, "cat", "읽기")) { return each(argv, copy_out); }
	if (named_as(name, "mkdir", "새폴더")) { return each_path(argv, UNIX64_SYS_MKDIR); }
	if (named_as(name, "rmdir", "폴더삭제")) { return each_path(argv, UNIX64_SYS_RMDIR); }
	if (named_as(name, "rm", "삭제")) { return each_path(argv, UNIX64_SYS_UNLINK); }
	if (named_as(name, "wc", "세기")) {
		size_t size = 0;

		status = each(argv, count_in);
		for (int i = 0; i < 3; i++) {
			size += decimal(text + size, counts[i]);
			text[size++] = i < 2 ? ' ' : '\n';
		}
		return put_bytes(1, text, size) != 0 ? 1 : status;
	}
	if (named_as(name, "sleep", "대기") && argc == 2 && number(argv[1]) >= 0) {
		return call(UNIX64_SYS_POLL, 0, 0, (uint64_t) number(argv[1]) * 1000, 0) != 0;
	}
	(void) put(2, name);
	(void) put(2, ": 잘못된 사용입니다.\n");
	return 2;
}
