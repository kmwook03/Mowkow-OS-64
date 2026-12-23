/* Pipes between forked and exec'd processes; raw syscalls, no libc. One mode
 * per run; tools/ipc_regression64.py boots and drives it.
 */
#define PROBE64 "ipc"
#include "unix_probe64.h"

#ifndef EXEC_LAUNCHER64
/* Three times what a pipe holds, so every stage has to wait for its peers. */
#define STREAM64 200000
#define OUTPUT64 "/ipc.out"

static unsigned char data64[8192];

static int64_t io64(uint64_t number, int fd, void *buffer, size_t size)
{
	return call64(number, (uintptr_t) fd, (uintptr_t) buffer, size, 0);
}

static void close64(int fd) { EXPECT64(call64(UNIX64_SYS_CLOSE, (uintptr_t) fd, 0, 0, 0), 0); }
static int64_t fork64(void) { return call64(UNIX64_SYS_FORK, 0, 0, 0, 0); }

static void pipe64(int32_t *fds)
{
	EXPECT64(call64(UNIX64_SYS_PIPE, (uintptr_t) fds, UNIX64_PIPE_CLOEXEC, 0, 0), 0);
}

static void sleep64(int milliseconds)
{
	uint64_t start = (uint64_t) call64(9, 0, 0, 0, 0);

	/* 100 Hz ticks. */
	while ((uint64_t) call64(9, 0, 0, 0, 0) - start < (uint64_t) milliseconds / 10) { }
}

static void reap64(int64_t pid, int expected)
{
	int32_t status = -1;

	EXPECT64(call64(UNIX64_SYS_WAITPID, (uintptr_t) pid, (uintptr_t) &status, 0, 0), pid);
	EXPECT64(status, expected);
}

static unsigned char stream64(uint32_t i) { return (unsigned char) (i * 7 + i / 251); }

/* Fork a stage: `mode` of this program between two descriptors. */
static int64_t stage64(const char *mode, int input, int output)
{
	const char *args[] = {"ioprobe", mode, NULL};
	const char *env[] = {NULL};
	int64_t pid = fork64();

	if (pid != 0) { return pid; }
	EXPECT64(call64(UNIX64_SYS_DUP2, (uintptr_t) input, 0, 0, 0), 0);
	EXPECT64(call64(UNIX64_SYS_DUP2, (uintptr_t) output, 1, 0, 0), 1);
	EXPECT64(call64(UNIX64_SYS_EXECVE, (uintptr_t) "/boot/ioprobe", (uintptr_t) args,
		(uintptr_t) env, 0), 0);
	return 0;
}

/* generate | add one | copy > file */
static void pipeline64(void)
{
	int32_t first[2], second[2];
	int64_t pids[3], count;
	uint32_t at = 0;
	int file = (int) call64(UNIX64_SYS_OPEN, (uintptr_t) OUTPUT64,
		UNIX64_OPEN_RDWR | UNIX64_OPEN_CREAT | UNIX64_OPEN_TRUNC | UNIX64_OPEN_CLOEXEC, 0, 0);

	EXPECT64(file >= 3, 1);
	pipe64(first);
	pipe64(second);
	pids[0] = stage64("generate", 0, first[1]);
	pids[1] = stage64("add", first[0], second[1]);
	pids[2] = stage64("copy", second[0], file);
	for (int i = 0; i < 2; i++) { close64(first[i]); close64(second[i]); }
	for (int i = 0; i < 3; i++) {
		EXPECT64(pids[i] > 0, 1);
		reap64(pids[i], 0);
	}
	EXPECT64(call64(UNIX64_SYS_SEEK, (uintptr_t) file, 0, 0, 0), 0);
	while ((count = io64(UNIX64_SYS_READ, file, data64, sizeof(data64))) > 0) {
		for (int64_t i = 0; i < count; i++, at++) {
			if (data64[i] != (unsigned char) (stream64(at) + 1)) { EXPECT64(at, -1); }
		}
	}
	EXPECT64(count, 0);
	EXPECT64(at, STREAM64);
	close64(file);
	EXPECT64(call64(UNIX64_SYS_UNLINK, (uintptr_t) OUTPUT64, 0, 0, 0), 0);
}

static void generate64(void)
{
	uint32_t at = 0;

	while (at < STREAM64) {
		size_t size = STREAM64 - at < 5000 ? STREAM64 - at : 5000;

		for (size_t i = 0; i < size; i++) { data64[i] = stream64(at++); }
		EXPECT64(io64(UNIX64_SYS_WRITE, 1, data64, size), (int64_t) size);
	}
}

static void filter64(int add)
{
	int64_t count;

	while ((count = io64(UNIX64_SYS_READ, 0, data64, sizeof(data64))) > 0) {
		for (int64_t i = 0; i < count; i++) { data64[i] = (unsigned char) (data64[i] + add); }
		EXPECT64(io64(UNIX64_SYS_WRITE, 1, data64, (size_t) count), count);
	}
	EXPECT64(count, 0);
}

/* A sleeping reader gets data, then EOF from the writer's exit alone. */
static void eof64(void)
{
	int32_t fds[2];
	int64_t pid;

	pipe64(fds);
	pid = fork64();
	if (pid == 0) {
		sleep64(100);
		EXPECT64(io64(UNIX64_SYS_WRITE, fds[1], "late", 4), 4);
		sleep64(100);
		stop64(3);
	}
	EXPECT64(pid > 0, 1);
	close64(fds[1]);
	EXPECT64(io64(UNIX64_SYS_READ, fds[0], data64, sizeof(data64)), 4);
	EXPECT64(io64(UNIX64_SYS_READ, fds[0], data64, sizeof(data64)), 0);
	close64(fds[0]);
	reap64(pid, 3 << 8);
}

/* A writer asleep on a full pipe fails when its reader goes. */
static void broken64(void)
{
	int32_t fds[2];
	int64_t pid;

	pipe64(fds);
	pid = fork64();
	if (pid == 0) {
		int64_t count;

		close64(fds[0]);
		do {
			count = io64(UNIX64_SYS_WRITE, fds[1], data64, sizeof(data64));
		} while (count > 0);
		EXPECT64(count, -32);
		stop64(0);
	}
	EXPECT64(pid > 0, 1);
	close64(fds[1]);
	EXPECT64(io64(UNIX64_SYS_READ, fds[0], data64, 10), 10);
	sleep64(200);
	close64(fds[0]);
	reap64(pid, 0);
}

/* Parent and child both wait on a pipe that nobody will write to. */
static void block64(void)
{
	int32_t fds[2];

	pipe64(fds);
	EXPECT64(fork64() >= 0, 1);
	message64("ipc: WAIT\n");
	EXPECT64(io64(UNIX64_SYS_READ, fds[0], data64, 1), 0);
}

void exec_probe_entry64(uintptr_t argument, char **legacy_argv)
{
	uint64_t *stack = (void *) argument;
	const char *mode = ((char **) (stack + 1))[1];

	(void) legacy_argv;
	EXPECT64(stack[0], 2);
	switch (mode[0]) {
	case 'g': generate64(); stop64(0); break;
	case 'a': filter64(1); stop64(0); break;
	case 'c': filter64(0); stop64(0); break;
	case 'b': block64(); break;
	case 'p': /* pipes */
		eof64();
		broken64();
		/* More pipes than exist at once, then stages reusing every slot. */
		for (int i = 0; i < 40; i++) {
			int32_t fds[2];

			pipe64(fds);
			close64(fds[0]);
			close64(fds[1]);
		}
		for (int i = 0; i < 5; i++) { pipeline64(); }
		break;
	default:
		EXPECT64(mode[0], 0);
	}
	pass64(mode);
}
#endif
