/* Pipes, signals and process groups between processes; raw syscalls, no libc. One mode
 * per run; tools/ipc_regression64.py boots and drives it.
 */
#define PROBE64 "ipc"
#include "unix_probe64.h"

#ifndef EXEC_LAUNCHER64
/* Three times what a pipe holds, so every stage has to wait for its peers. */
#define STREAM64 200000
#define OUTPUT64 "/ipc.out"
#define SIGBIT64(number) (1 << ((number) - 1))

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

static volatile int handled64, last_signal64;
static void handler64(int number) { handled64++; last_signal64 = number; }
static void fault_handler64(int number) { stop64(number); }

static void fault64(void)
{
	volatile int *volatile nowhere = NULL;

	*nowhere = 1;
}

void signal_restorer64(void);
__asm__ (".text\nsignal_restorer64:\n"
#ifdef __aarch64__
	"mov x8, #0x114\nsvc #0\nbrk #0\n");
#else
	"mov $0x114, %eax\nint $0x80\nud2\n");
#endif

static void act64(unsigned int number, void (*handler)(int), uint32_t flags)
{
	struct UNIX_SIGACTION64 action = {(uintptr_t) handler,
		(uintptr_t) signal_restorer64, 0, flags};

	EXPECT64(call64(UNIX64_SYS_SIGACTION, number, (uintptr_t) &action, 0, 0), 0);
}

static int64_t kill64(int64_t pid, unsigned int number)
{
	return call64(UNIX64_SYS_KILL, (uintptr_t) pid, number, 0, 0);
}

/* A child that waits on `fd` for one byte and exits with it. */
static int64_t reader64(int fd)
{
	int64_t pid = fork64();

	EXPECT64(pid >= 0, 1);
	if (pid == 0) {
		EXPECT64(io64(UNIX64_SYS_READ, fd, data64, 1), 1);
		stop64(data64[0]);
	}
	return pid;
}

static void wait_status64(int64_t pid, unsigned int options, int expected)
{
	int32_t status = -1;

	EXPECT64(call64(UNIX64_SYS_WAITPID, (uintptr_t) pid, (uintptr_t) &status, options, 0), pid);
	EXPECT64(status, expected);
}

/* A handler interrupts a sleeping read, which SA_RESTART resumes. */
static void interrupt64(void)
{
	int64_t parent = call64(UNIX64_SYS_GETPID, 0, 0, 0, 0);

	for (int again = 0; again < 2; again++) {
		int32_t fds[2];
		int64_t pid;

		handled64 = 0;
		act64(UNIX64_SIGUSR1, handler64, again ? UNIX64_SA_RESTART : 0);
		pipe64(fds);
		pid = fork64();
		if (pid == 0) {
			sleep64(100);
			EXPECT64(kill64(parent, UNIX64_SIGUSR1), 0);
			sleep64(100);
			EXPECT64(io64(UNIX64_SYS_WRITE, fds[1], "x", 1), 1);
			stop64(0);
		}
		EXPECT64(io64(UNIX64_SYS_READ, fds[0], data64, 1), again ? 1 : -4);
		EXPECT64(handled64, 1);
		EXPECT64(last_signal64, UNIX64_SIGUSR1);
		reap64(pid, 0);
		close64(fds[0]);
		close64(fds[1]);
	}
	/* SIGCHLD does the same to a parent that asked for it. */
	int32_t fds[2];

	handled64 = 0;
	act64(UNIX64_SIGCHLD, handler64, 0);
	pipe64(fds);
	int64_t pid = fork64();

	if (pid == 0) { sleep64(100); stop64(4); }
	EXPECT64(io64(UNIX64_SYS_READ, fds[0], data64, 1), -4);
	EXPECT64(last_signal64, UNIX64_SIGCHLD);
	reap64(pid, 4 << 8);
	act64(UNIX64_SIGCHLD, NULL, 0);
	close64(fds[0]);
	close64(fds[1]);
}

/* Stop, continue and kill a group whose members sleep on a pipe and spin. */
static void job64(void)
{
	int32_t fds[2];
	int64_t sleeper, spinner;

	pipe64(fds);
	sleeper = reader64(fds[0]);
	EXPECT64(call64(UNIX64_SYS_SETPGID, (uintptr_t) sleeper, 0, 0, 0), 0);
	spinner = fork64();
	if (spinner == 0) { for (;;) { __asm__ volatile ("" ::: "memory"); } }
	EXPECT64(call64(UNIX64_SYS_SETPGID, (uintptr_t) spinner, (uintptr_t) sleeper, 0, 0), 0);
	EXPECT64(call64(UNIX64_SYS_GETPGID, (uintptr_t) spinner, 0, 0, 0), sleeper);
	sleep64(50);
	EXPECT64(kill64(-sleeper, UNIX64_SIGTSTP), 0);
	wait_status64(sleeper, UNIX64_WAIT_UNTRACED, UNIX64_SIGTSTP << 8 | 0x7f);
	wait_status64(spinner, UNIX64_WAIT_UNTRACED, UNIX64_SIGTSTP << 8 | 0x7f);
	/* Stopped, it does not take the byte. */
	EXPECT64(io64(UNIX64_SYS_WRITE, fds[1], "A", 1), 1);
	sleep64(50);
	EXPECT64(call64(UNIX64_SYS_WAITPID, (uintptr_t) -sleeper, 0, UNIX64_WAIT_NOHANG, 0), 0);
	EXPECT64(kill64(-sleeper, UNIX64_SIGCONT), 0);
	wait_status64(spinner, UNIX64_WAIT_CONTINUED, UNIX64_WAIT_CONTINUED_STATUS);
	/* The read it was stopped in went on. */
	reap64(sleeper, 'A' << 8);
	EXPECT64(kill64(-sleeper, UNIX64_SIGINT), 0);
	reap64(spinner, UNIX64_SIGINT);
	EXPECT64(kill64(-sleeper, 0), -3);
	sleeper = reader64(fds[0]);
	sleep64(50);
	EXPECT64(kill64(sleeper, UNIX64_SIGSTOP), 0);
	wait_status64(sleeper, UNIX64_WAIT_UNTRACED, UNIX64_SIGSTOP << 8 | 0x7f);
	EXPECT64(kill64(sleeper, UNIX64_SIGKILL), 0);
	reap64(sleeper, UNIX64_SIGKILL);
	close64(fds[0]);
	close64(fds[1]);
}

static void signals64(void)
{
	int64_t self = call64(UNIX64_SYS_GETPID, 0, 0, 0, 0), pid;

	interrupt64();
	job64();
	/* Blocked until SIGSUSPEND lets it in, so it cannot be missed. */
	handled64 = 0;
	EXPECT64(call64(UNIX64_SYS_SIGMASK, UNIX64_SIG_BLOCK, SIGBIT64(UNIX64_SIGUSR1), 0, 0), 0);
	pid = fork64();
	if (pid == 0) { EXPECT64(kill64(self, UNIX64_SIGUSR1), 0); stop64(0); }
	reap64(pid, 0);
	EXPECT64(call64(UNIX64_SYS_SIGPENDING, 0, 0, 0, 0), SIGBIT64(UNIX64_SIGUSR1));
	EXPECT64(handled64, 0);
	EXPECT64(call64(UNIX64_SYS_SIGSUSPEND, 0, 0, 0, 0), -4);
	EXPECT64(handled64, 1);
	EXPECT64(call64(UNIX64_SYS_SIGMASK, UNIX64_SIG_SETMASK, 0, 0, 0), SIGBIT64(UNIX64_SIGUSR1));
	/* A fault with a handler, then the same without. */
	pid = fork64();
	if (pid == 0) {
		act64(UNIX64_SIGSEGV, fault_handler64, 0);
		fault64();
		stop64(0);
	}
	reap64(pid, UNIX64_SIGSEGV << 8);
	pid = fork64();
	if (pid == 0) { fault64(); stop64(0); }
	reap64(pid, UNIX64_SIGSEGV);
	pid = fork64();
	if (pid == 0) {
		EXPECT64(call64(UNIX64_SYS_SETSID, 0, 0, 0, 0), call64(UNIX64_SYS_GETPID, 0, 0, 0, 0));
		EXPECT64(call64(UNIX64_SYS_SETSID, 0, 0, 0, 0), -1);
		stop64(0);
	}
	reap64(pid, 0);
	/* This program leads the session the kernel console gave it. */
	EXPECT64(call64(UNIX64_SYS_GETSID, 0, 0, 0, 0), self);
	/* Its group has no job control above it: a stop would be forever. */
	EXPECT64(kill64(self, UNIX64_SIGTSTP), 0);
}

/* A writer asleep on a full pipe fails when its reader goes. */
static void broken64(int ignore)
{
	int32_t fds[2];
	int64_t pid;

	pipe64(fds);
	pid = fork64();
	if (pid == 0) {
		int64_t count;

		if (ignore) { act64(UNIX64_SIGPIPE, (void (*)(int)) UNIX64_SIG_IGN, 0); }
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
	reap64(pid, ignore ? 0 : UNIX64_SIGPIPE);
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
		broken64(0);
		broken64(1);
		/* More pipes than exist at once, then stages reusing every slot. */
		for (int i = 0; i < 40; i++) {
			int32_t fds[2];

			pipe64(fds);
			close64(fds[0]);
			close64(fds[1]);
		}
		for (int i = 0; i < 5; i++) { pipeline64(); }
		break;
	case 's': signals64(); break;
	default:
		EXPECT64(mode[0], 0);
	}
	pass64(mode);
}
#endif
