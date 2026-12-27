/* Freestanding UNIX probes: raw syscalls, no libc. Define PROBE64, the name its
 * output carries, first. With EXEC_LAUNCHER64 this is the whole program: a
 * legacy app that execs /boot/ioprobe with its own argument.
 */
#ifndef MOWKOW64_UNIX_PROBE64_H
#define MOWKOW64_UNIX_PROBE64_H

#include <mowkow/syscall64.h>
#include <stddef.h>
#include <stdint.h>

void exec_probe_entry64(uintptr_t argument, char **legacy_argv);

static int64_t call64(uint64_t number, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d)
{
	return unix64_syscall6(number, a, b, c, d, 0, 0);
}

static void message64(const char *text)
{
	size_t size = 0;

	while (text[size] != 0) { size++; }
#ifdef EXEC_LAUNCHER64
	(void) call64(2, 1, (uintptr_t) text, size, 0);
#else
	(void) call64(UNIX64_SYS_WRITE, 1, (uintptr_t) text, size, 0);
#endif
}

#ifdef EXEC_LAUNCHER64
void exec_probe_entry64(uintptr_t argument, char **legacy_argv)
{
	char *args[] = {"ioprobe", argument > 1 ? legacy_argv[1] : "", NULL};
	char *env[] = {NULL};

	(void) call64(UNIX64_SYS_EXECVE, (uintptr_t) "/boot/ioprobe", (uintptr_t) args,
		(uintptr_t) env, 0);
	message64(PROBE64 ": FAIL launcher\n");
	(void) call64(1, 1, 0, 0, 0);
	__builtin_trap();
}
#else
static void stop64(int status)
{
	(void) call64(UNIX64_SYS_EXIT, (uintptr_t) status, 0, 0, 0);
	__builtin_trap();
}

static void require64(int64_t actual, int64_t expected, unsigned int line)
{
	char text[] = PROBE64 ": FAIL line 0000 result -0000\n";
	const int digits = (int) sizeof(PROBE64) + 11;
	uint64_t value = (uint64_t) (actual < 0 ? -actual : actual);

	if (actual == expected) { return; }
	for (int i = 0; i < 4; i++) {
		text[digits + 3 - i] = (char) ('0' + line % 10);
		text[digits + 16 - i] = (char) ('0' + value % 10);
		line /= 10;
		value /= 10;
	}
	text[digits + 12] = actual < 0 ? '-' : '+';
	message64(text);
	stop64(1);
}
#define EXPECT64(actual, expected) require64((int64_t) (actual), (expected), __LINE__)


static inline void pass64(const char *mode)
{
	message64(PROBE64 ": PASS ");
	message64(mode);
	message64("\n");
	stop64(0);
}
#endif

#endif
