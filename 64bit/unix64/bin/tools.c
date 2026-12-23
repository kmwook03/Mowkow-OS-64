/* Small commands in one program, which acts by the name it was called. BusyBox
 * is to replace them.
 */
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

int main(int argc, char **argv, char **envp)
{
	const char *name = argc > 0 ? argv[0] : "";
	char text[64];
	int status;

	(void) envp;
	for (const char *at = name; *at != '\0'; at++) {
		if (*at == '/') { name = at + 1; }
	}
	if (equal(name, "cat")) { return each(argv, copy_out); }
	if (equal(name, "mkdir")) { return each_path(argv, UNIX64_SYS_MKDIR); }
	if (equal(name, "rmdir")) { return each_path(argv, UNIX64_SYS_RMDIR); }
	if (equal(name, "rm")) { return each_path(argv, UNIX64_SYS_UNLINK); }
	if (equal(name, "wc")) {
		size_t size = 0;

		status = each(argv, count_in);
		for (int i = 0; i < 3; i++) {
			size += decimal(text + size, counts[i]);
			text[size++] = i < 2 ? ' ' : '\n';
		}
		return put_bytes(1, text, size) != 0 ? 1 : status;
	}
	if (equal(name, "sleep") && argc == 2 && number(argv[1]) >= 0) {
		return call(UNIX64_SYS_POLL, 0, 0, (uint64_t) number(argv[1]) * 1000, 0) != 0;
	}
	(void) put(2, name);
	(void) put(2, ": 잘못된 사용입니다.\n");
	return 2;
}
