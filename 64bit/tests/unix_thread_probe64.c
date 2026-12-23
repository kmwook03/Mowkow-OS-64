/* Threads of one process: scheduling, futexes, exit, exec, fork, signals and shared
 * descriptors; raw syscalls, no libc. tools/thread_regression64.py drives it.
 */
#define PROBE64 "thread"
#include "unix_probe64.h"

#ifndef EXEC_LAUNCHER64
#define THREADS64 15
#define SIGBIT64(number) (1 << ((number) - 1))

/* What a thread pointer points at. */
struct WORKER64 {
	struct WORKER64 *self;
	uintptr_t pad;
	int32_t done;
	int32_t index;
	int64_t tid;
	int64_t result;
	void (*body)(struct WORKER64 *worker);
};

static _Alignas(16) unsigned char stacks64[THREADS64][8192];
static _Alignas(16) struct WORKER64 workers64[THREADS64];
static int32_t lock64, turn64, ready64;
static volatile uint64_t counter64;
static int32_t pipe64[2];

static struct WORKER64 *self64(void)
{
	struct WORKER64 *worker;

#ifdef __aarch64__
	__asm__ volatile ("mrs %0, tpidr_el0" : "=r" (worker));
#else
	__asm__ volatile ("mov %%fs:0, %0" : "=r" (worker));
#endif
	return worker;
}

static int64_t wait64(int32_t *word, int32_t value)
{
	return call64(UNIX64_SYS_FUTEX_WAIT, (uintptr_t) word, (uint32_t) value, 0, 0);
}

static int64_t wake64(int32_t *word)
{
	return call64(UNIX64_SYS_FUTEX_WAKE, (uintptr_t) word, 0, 0, 0);
}

static void sleep64(int milliseconds)
{
	EXPECT64(call64(UNIX64_SYS_POLL, 0, 0, (uintptr_t) milliseconds, 0), 0);
}

static void entry64(uintptr_t argument)
{
	struct WORKER64 *worker = (struct WORKER64 *) argument;

	EXPECT64(self64() == worker, 1);
	/* The creator may store the same value only after this thread has run. */
	worker->tid = call64(UNIX64_SYS_THREAD_ID, 0, 0, 0, 0);
	worker->body(worker);
	(void) call64(UNIX64_SYS_THREAD_EXIT, (uintptr_t) &worker->done, 0, 0, 0);
	__builtin_trap();
}

static int64_t start64(int index, void (*body)(struct WORKER64 *))
{
	struct WORKER64 *worker = &workers64[index];

	*worker = (struct WORKER64) {.self = worker, .index = index, .body = body};
	worker->tid = call64(UNIX64_SYS_THREAD_CREATE, (uintptr_t) entry64,
		(uintptr_t) stacks64[index] + sizeof(stacks64[index]), (uintptr_t) worker,
		(uintptr_t) worker);
	return worker->tid;
}

static void join64(int index)
{
	struct WORKER64 *worker = &workers64[index];

	while (__atomic_load_n(&worker->done, __ATOMIC_ACQUIRE) == 0) {
		(void) wait64(&worker->done, 0);
	}
}

/* 0 free, 1 held, 2 held and wanted. */
static void acquire64(void)
{
	int32_t old = 0;

	if (__atomic_compare_exchange_n(&lock64, &old, 1, 0, __ATOMIC_ACQUIRE,
		__ATOMIC_RELAXED)) { return; }
	while (__atomic_exchange_n(&lock64, 2, __ATOMIC_ACQUIRE) != 0) { (void) wait64(&lock64, 2); }
}

static void release64(void)
{
	if (__atomic_exchange_n(&lock64, 0, __ATOMIC_RELEASE) == 2) { (void) wake64(&lock64); }
}

/* Not atomic on purpose: only the lock keeps the count right. */
static void count64(struct WORKER64 *worker)
{
#ifdef __SSE2__
	double value = worker->index + 0.5;
#endif

	for (int i = 0; i < 20000; i++) {
		uint64_t seen;

		acquire64();
		seen = counter64;
		if (i % 64 == 0) { for (volatile int spin = 0; spin < 200; spin++) { } }
		counter64 = seen + 1;
		release64();
#ifdef __SSE2__
		value = value * 0.5 + (worker->index + 0.5) * 0.5;
#endif
		if (self64() != worker) { EXPECT64(worker->index, -1); }
	}
	/* Floating-point registers and the ID belong to the thread as well. */
#ifdef __SSE2__
	EXPECT64(value == worker->index + 0.5, 1);
#endif
	worker->result = call64(UNIX64_SYS_THREAD_ID, 0, 0, 0, 0);
}

/* Each round every thread sleeps until the one before it has gone: a single
 * lost wake stops the ring for good.
 */
static void ring64(struct WORKER64 *worker)
{
	for (int32_t round = 0; round < 500; round++) {
		int32_t mine = round * 4 + worker->index, now;

		while ((now = __atomic_load_n(&turn64, __ATOMIC_ACQUIRE)) != mine) {
			(void) wait64(&turn64, now);
		}
		__atomic_store_n(&turn64, mine + 1, __ATOMIC_RELEASE);
		(void) wake64(&turn64);
	}
}

static void empty64(struct WORKER64 *worker) { worker->result = 1; }

static void hold64(struct WORKER64 *worker)
{
	(void) worker;
	while (__atomic_load_n(&ready64, __ATOMIC_ACQUIRE) == 0) { (void) wait64(&ready64, 0); }
}

static void run64(void)
{
	uintptr_t stack = (uintptr_t) stacks64[1], self = (uintptr_t) &workers64[0];
	int64_t tids[8];

	EXPECT64(call64(UNIX64_SYS_THREAD_CREATE, (uintptr_t) entry64, stack + 8, self, 0), -22);
	EXPECT64(call64(UNIX64_SYS_THREAD_CREATE, (uintptr_t) entry64, stack, self + 8, 0), -22);
	EXPECT64(call64(UNIX64_SYS_THREAD_CREATE, 16, stack, self, 0), -14);
	EXPECT64(call64(UNIX64_SYS_THREAD_CREATE, (uintptr_t) entry64, 16, self, 0), -14);
	EXPECT64(call64(UNIX64_SYS_THREAD_ID, 0, 0, 0, 0), call64(UNIX64_SYS_GETPID, 0, 0, 0, 0));

	for (int i = 0; i < 8; i++) { EXPECT64((tids[i] = start64(i, count64)) > 0, 1); }
	for (int i = 0; i < 8; i++) {
		join64(i);
		EXPECT64(workers64[i].result, tids[i]);
	}
	EXPECT64(counter64, 8 * 20000);
	for (int i = 0; i < 4; i++) { EXPECT64(start64(i, ring64) > 0, 1); }
	for (int i = 0; i < 4; i++) { join64(i); }
	EXPECT64(turn64, 2000);

	/* The limit, then that everything taken comes back. */
	for (int i = 0; i < THREADS64; i++) { EXPECT64(start64(i, hold64) > 0, 1); }
	EXPECT64(call64(UNIX64_SYS_THREAD_CREATE, (uintptr_t) entry64, stack, self, 0), -11);
	ready64 = 1;
	(void) wake64(&ready64);
	for (int i = 0; i < THREADS64; i++) { join64(i); }
	for (int i = 0; i < 500; i++) {
		int64_t tid = start64(i % THREADS64, empty64);

		/* The last one may still be on its way out. */
		if (tid == -11) { sleep64(10); i--; continue; }
		EXPECT64(tid > 0, 1);
		join64(i % THREADS64);
		EXPECT64(workers64[i % THREADS64].result, 1);
	}
}

static void reap64(int64_t pid, int expected)
{
	int32_t status = -1;

	EXPECT64(pid > 0, 1);
	EXPECT64(call64(UNIX64_SYS_WAITPID, (uintptr_t) pid, (uintptr_t) &status, 0, 0), pid);
	EXPECT64(status, expected);
}

static void read64(struct WORKER64 *worker)
{
	char byte;

	(void) __atomic_fetch_add(&ready64, 1, __ATOMIC_RELEASE);
	worker->result = call64(UNIX64_SYS_READ, (uintptr_t) pipe64[0], (uintptr_t) &byte, 1, 0);
}

static void futex64(struct WORKER64 *worker)
{
	(void) __atomic_fetch_add(&ready64, 1, __ATOMIC_RELEASE);
	worker->result = wait64(&worker->done, 0);
}

static void doze64(struct WORKER64 *worker)
{
	(void) __atomic_fetch_add(&ready64, 1, __ATOMIC_RELEASE);
	worker->result = call64(UNIX64_SYS_POLL, 0, 0, (uintptr_t) -1, 0);
}

static void spin64(struct WORKER64 *worker)
{
	(void) worker;
	(void) __atomic_fetch_add(&ready64, 1, __ATOMIC_RELEASE);
	for (;;) { counter64 = counter64 + 1; }
}

static void child64(struct WORKER64 *worker)
{
	(void) __atomic_fetch_add(&ready64, 1, __ATOMIC_RELEASE);
	worker->result = call64(UNIX64_SYS_WAITPID, (uintptr_t) -1, 0, 0, 0);
}

/* Threads in every kind of wait, and one that never leaves user mode. */
static void crowd64(void)
{
	void (*const bodies[])(struct WORKER64 *) = {read64, futex64, doze64, spin64, child64};
	int64_t pid = call64(UNIX64_SYS_FORK, 0, 0, 0, 0);

	/* For child64 to wait for. It goes away as an orphan. */
	if (pid == 0) { sleep64(400); stop64(0); }
	ready64 = 0;
	for (int i = 0; i < 5; i++) { EXPECT64(start64(i + 1, bodies[i]) > 0, 1); }
	while (__atomic_load_n(&ready64, __ATOMIC_ACQUIRE) != 5) { sleep64(10); }
	sleep64(20);
}

static void leave64(struct WORKER64 *worker)
{
	(void) worker;
	sleep64(30);
	stop64(21);
}

static void crash64(struct WORKER64 *worker)
{
	volatile uintptr_t nowhere = 16;

	(void) worker;
	sleep64(30);
	*(volatile int *) nowhere = 1;
}

static const char *const exec_args64[] = {"ioprobe", "alone", NULL};
static const char *const empty_env64[] = {NULL};

static int64_t exec64(const char *path)
{
	return call64(UNIX64_SYS_EXECVE, (uintptr_t) path, (uintptr_t) exec_args64,
		(uintptr_t) empty_env64, 0);
}

static void execs64(struct WORKER64 *worker)
{
	(void) worker;
	sleep64(30);
	(void) call64(UNIX64_SYS_SIGMASK, UNIX64_SIG_BLOCK, SIGBIT64(UNIX64_SIGUSR1), 0, 0);
	EXPECT64(call64(UNIX64_SYS_THREAD_KILL, (uintptr_t) worker->tid, UNIX64_SIGUSR1, 0, 0), 0);
	EXPECT64(exec64("/boot/missing"), -2);
	EXPECT64(exec64("/boot/ioprobe"), 0);
}

static void thread_exit64(void)
{
	(void) call64(UNIX64_SYS_THREAD_EXIT, 0, 0, 0, 0);
	__builtin_trap();
}

/* Every way a process with waiting threads can end or change. */
static void ends64(void)
{
	for (int mode = 0; mode < 9; mode++) {
		static const int expected[] = {
			17 << 8, 21 << 8, 21 << 8, 11, 9, 33 << 8, 33 << 8, 33 << 8, 0
		};
		int64_t pid = call64(UNIX64_SYS_FORK, 0, 0, 0, 0);

		if (pid != 0) {
			if (mode == 4) {
				sleep64(300);
				EXPECT64(call64(UNIX64_SYS_KILL, (uintptr_t) pid, UNIX64_SIGKILL, 0, 0), 0);
			}
			reap64(pid, expected[mode]);
			continue;
		}
		/* A signal nobody lets in must reach the new program. */
		if (mode == 5) {
			(void) call64(UNIX64_SYS_SIGMASK, UNIX64_SIG_BLOCK, SIGBIT64(UNIX64_SIGUSR1), 0, 0);
		}
		if (mode < 8) { crowd64(); }
		switch (mode) {
		case 0: stop64(17); break;
		case 1: EXPECT64(start64(0, leave64) > 0, 1); read64(&workers64[0]); break;
		case 2: EXPECT64(start64(0, leave64) > 0, 1); thread_exit64(); break;
		case 3: EXPECT64(start64(0, crash64) > 0, 1); futex64(&workers64[0]); break;
		case 4: doze64(&workers64[0]); break;
		case 5:
			(void) call64(UNIX64_SYS_KILL, (uintptr_t) call64(UNIX64_SYS_GETPID, 0, 0, 0, 0),
				UNIX64_SIGUSR1, 0, 0);
			EXPECT64(exec64("/boot/ioprobe"), 0);
			break;
		case 6: EXPECT64(start64(0, execs64) > 0, 1); read64(&workers64[0]); break;
		case 7: EXPECT64(start64(0, execs64) > 0, 1); thread_exit64(); break;
		default: EXPECT64(start64(0, empty64) > 0, 1); thread_exit64(); break;
		}
		stop64(99);
	}
}

/* What exec left: one thread, the process ID, and the caller's mask and signal. */
static void alone64(void)
{
	EXPECT64(call64(UNIX64_SYS_THREAD_ID, 0, 0, 0, 0), call64(UNIX64_SYS_GETPID, 0, 0, 0, 0));
	EXPECT64(call64(UNIX64_SYS_SIGPENDING, 0, 0, 0, 0), SIGBIT64(UNIX64_SIGUSR1));
	EXPECT64(call64(UNIX64_SYS_SIGMASK, UNIX64_SIG_BLOCK, 0, 0, 0), SIGBIT64(UNIX64_SIGUSR1));
	stop64(33);
}

static void forks64(struct WORKER64 *worker)
{
	int64_t pid = call64(UNIX64_SYS_FORK, 0, 0, 0, 0);

	if (pid == 0) {
		uint64_t before = counter64;

		/* Only this thread came along, and it is the first one now. */
		EXPECT64(self64() == worker, 1);
		EXPECT64(call64(UNIX64_SYS_THREAD_ID, 0, 0, 0, 0), call64(UNIX64_SYS_GETPID, 0, 0, 0, 0));
		sleep64(50);
		EXPECT64(counter64 == before, 1);
		stop64(12);
	}
	reap64(pid, 12 << 8);
}

void signal_restorer64(void);
__asm__ (".text\nsignal_restorer64:\n"
#ifdef __aarch64__
	"mov x8, #0x114\nsvc #0\nbrk #0\n");
#else
	"mov $0x114, %eax\nint $0x80\nud2\n");
#endif
static volatile int32_t handled64[THREADS64];
static void handler64(int number)
{
	(void) number;
	handled64[self64()->index]++;
}

static void act64(unsigned int number)
{
	struct UNIX_SIGACTION64 action = {
		.handler = (uintptr_t) handler64, .restorer = (uintptr_t) signal_restorer64
	};

	EXPECT64(call64(UNIX64_SYS_SIGACTION, number, (uintptr_t) &action, 0, 0), 0);
}

static void ticks64(struct WORKER64 *worker)
{
	(void) worker;
	for (;;) {
		EXPECT64(call64(UNIX64_SYS_WRITE, (uintptr_t) pipe64[1], (uintptr_t) "t", 1, 0), 1);
		sleep64(10);
	}
}

/* Whether the ticking child writes anything within 100 ms. */
static int ticking64(void)
{
	struct UNIX_POLL64 poll = {.fd = pipe64[0], .events = UNIX64_POLLIN};
	char bytes[64];

	/* What it wrote before does not count. */
	while (call64(UNIX64_SYS_POLL, (uintptr_t) &poll, 1, 0, 0) == 1) {
		EXPECT64(call64(UNIX64_SYS_READ, (uintptr_t) pipe64[0], (uintptr_t) bytes, 64, 0) > 0, 1);
	}
	return (int) call64(UNIX64_SYS_POLL, (uintptr_t) &poll, 1, 100, 0);
}

static void send64(int64_t pid, unsigned int number)
{
	EXPECT64(call64(UNIX64_SYS_KILL, (uintptr_t) pid, number, 0, 0), 0);
}

static void signals64(void)
{
	const uintptr_t usr1 = SIGBIT64(UNIX64_SIGUSR1);
	int64_t pid = call64(UNIX64_SYS_GETPID, 0, 0, 0, 0);
	int32_t status = 0;

	/* Handlers look at the thread pointer, so the first thread needs one. */
	workers64[0] = (struct WORKER64) {.self = &workers64[0]};
	EXPECT64(call64(UNIX64_SYS_TCB_SET, (uintptr_t) &workers64[0], 0, 0, 0), 0);
	act64(UNIX64_SIGUSR1);
	/* Every thread blocks it, so it waits for the process until one does not. */
	(void) call64(UNIX64_SYS_SIGMASK, UNIX64_SIG_BLOCK, usr1, 0, 0);
	EXPECT64(start64(1, futex64) > 0, 1);
	sleep64(30);
	send64(pid, UNIX64_SIGUSR1);
	sleep64(30);
	EXPECT64(handled64[0] + handled64[1], 0);
	EXPECT64(call64(UNIX64_SYS_SIGPENDING, 0, 0, 0, 0), (int64_t) usr1);
	EXPECT64(call64(UNIX64_SYS_SIGMASK, UNIX64_SIG_SETMASK, 0, 0, 0), (int64_t) usr1);
	EXPECT64(handled64[0], 1);
	(void) wake64(&workers64[1].done);
	join64(1);
	EXPECT64(workers64[1].result, 0);
	/* The one that blocks it is passed over. */
	EXPECT64(start64(2, doze64) > 0, 1);
	sleep64(30);
	(void) call64(UNIX64_SYS_SIGMASK, UNIX64_SIG_BLOCK, usr1, 0, 0);
	send64(pid, UNIX64_SIGUSR1);
	join64(2);
	EXPECT64(handled64[2], 1);
	EXPECT64(workers64[2].result, -4);
	/* One of several sleepers, named by its ID. */
	(void) call64(UNIX64_SYS_SIGMASK, UNIX64_SIG_SETMASK, 0, 0, 0);
	EXPECT64(start64(3, doze64) > 0, 1);
	EXPECT64(start64(4, doze64) > 0, 1);
	sleep64(30);
	EXPECT64(call64(UNIX64_SYS_THREAD_KILL, (uintptr_t) workers64[4].tid, 0, 0, 0), 0);
	EXPECT64(call64(UNIX64_SYS_THREAD_KILL, (uintptr_t) workers64[4].tid, UNIX64_SIGUSR1, 0, 0), 0);
	join64(4);
	EXPECT64(handled64[4], 1);
	EXPECT64(workers64[4].result, -4);
	EXPECT64(handled64[3] + handled64[0], 1);
	EXPECT64(workers64[3].done, 0);
	EXPECT64(call64(UNIX64_SYS_THREAD_KILL, (uintptr_t) workers64[4].tid, 0, 0, 0), -3);

	/* A stop holds all threads and a continue lets all go. */
	EXPECT64(call64(UNIX64_SYS_PIPE, (uintptr_t) pipe64, 0, 0, 0), 0);
	pid = call64(UNIX64_SYS_FORK, 0, 0, 0, 0);
	if (pid == 0) {
		EXPECT64(start64(5, ticks64) > 0, 1);
		spin64(&workers64[0]);
	}
	EXPECT64(ticking64(), 1);
	for (int i = 0; i < 3; i++) {
		send64(pid, UNIX64_SIGSTOP);
		EXPECT64(call64(UNIX64_SYS_WAITPID, (uintptr_t) pid, (uintptr_t) &status, 2, 0), pid);
		EXPECT64(status, UNIX64_SIGSTOP << 8 | 0x7f);
		sleep64(20);
		EXPECT64(ticking64(), 0);
		send64(pid, UNIX64_SIGCONT);
		EXPECT64(ticking64(), 1);
	}
	send64(pid, UNIX64_SIGSTOP);
	send64(pid, UNIX64_SIGKILL);
	reap64(pid, UNIX64_SIGKILL);
}

static void opens64(struct WORKER64 *worker)
{
	for (int i = 0; i < 30; i++) {
		int64_t fd = call64(UNIX64_SYS_OPEN, (uintptr_t) "/boot/ioprobe", 0, 0, 0);

		EXPECT64(fd > 2, 1);
		EXPECT64(call64(UNIX64_SYS_SEEK, (uintptr_t) fd, (uintptr_t) worker->index, 0, 0),
			worker->index);
		sleep64(0);
		EXPECT64(call64(UNIX64_SYS_SEEK, (uintptr_t) fd, 0, 1, 0), worker->index);
		EXPECT64(call64(UNIX64_SYS_CLOSE, (uintptr_t) fd, 0, 0, 0), 0);
	}
}

static void moves64(struct WORKER64 *worker)
{
	char text[16];

	for (int i = 0; i < 60; i++) {
		EXPECT64(call64(UNIX64_SYS_CHDIR, (uintptr_t) (worker->index & 1 ? "/boot" : "/tmp"),
			0, 0, 0), 0);
		/* One of the two, never a mixture. */
		int64_t length = call64(UNIX64_SYS_GETCWD, (uintptr_t) text, sizeof(text), 0, 0);

		EXPECT64(length, text[1] == 'b' ? 6 : 5);
		EXPECT64(text[1] == 'b' ? text[4] == 't' : text[3] == 'p', 1);
	}
}

static void allocates64(struct WORKER64 *worker)
{
	for (int i = 0; i < 60; i++) {
		const size_t size = 4096 * (size_t) (1 + (i + worker->index) % 16);
		volatile uint64_t *data = (volatile uint64_t *)
			call64(UNIX64_SYS_ANON_ALLOC, size, 0, 0, 0);

		EXPECT64((int64_t) (uintptr_t) data > 0, 1);
		for (size_t at = 0; at < size / 8; at += 64) {
			EXPECT64(data[at], 0);
			data[at] = (uint64_t) worker->tid;
		}
		sleep64(0);
		for (size_t at = 0; at < size / 8; at += 64) { EXPECT64(data[at], worker->tid); }
		EXPECT64(call64(UNIX64_SYS_ANON_FREE, (uintptr_t) data, size, 0, 0), 0);
	}
}

static void files64(void)
{
	struct UNIX_SIGACTION64 ignore = {.handler = UNIX64_SIG_IGN};
	void (*const bodies[])(struct WORKER64 *) = {opens64, moves64, allocates64};

	EXPECT64(call64(UNIX64_SYS_SIGACTION, UNIX64_SIGPIPE, (uintptr_t) &ignore, 0, 0), 0);
	EXPECT64(call64(UNIX64_SYS_PIPE, (uintptr_t) pipe64, 0, 0, 0), 0);
	EXPECT64(start64(0, read64) > 0, 1);
	sleep64(30);
	/* The number is reused; the sleeping read stays with its pipe. */
	EXPECT64(call64(UNIX64_SYS_CLOSE, (uintptr_t) pipe64[0], 0, 0, 0), 0);
	EXPECT64(call64(UNIX64_SYS_OPEN, (uintptr_t) "/boot/ioprobe", 0, 0, 0), pipe64[0]);
	EXPECT64(call64(UNIX64_SYS_WRITE, (uintptr_t) pipe64[1], (uintptr_t) "x", 1, 0), 1);
	join64(0);
	EXPECT64(workers64[0].result, 1);
	EXPECT64(call64(UNIX64_SYS_WRITE, (uintptr_t) pipe64[1], (uintptr_t) "x", 1, 0), -32);
	for (int kind = 0; kind < 3; kind++) {
		for (int i = 0; i < 6; i++) { EXPECT64(start64(i, bodies[kind]) > 0, 1); }
		for (int i = 0; i < 6; i++) { join64(i); }
	}
	EXPECT64(call64(UNIX64_SYS_OPEN, (uintptr_t) "/boot/ioprobe", 0, 0, 0), pipe64[1] + 1);

	/* Two threads wait for two children; each gets one. */
	ready64 = 0;
	for (int i = 0; i < 2; i++) {
		int64_t pid = call64(UNIX64_SYS_FORK, 0, 0, 0, 0);

		if (pid == 0) { sleep64(100); stop64(0); }
		EXPECT64(pid > 0, 1);
	}
	for (int i = 0; i < 2; i++) { EXPECT64(start64(i, child64) > 0, 1); }
	for (int i = 0; i < 2; i++) { join64(i); EXPECT64(workers64[i].result > 0, 1); }
	EXPECT64(workers64[0].result != workers64[1].result, 1);

	/* A fork from a further thread, while another one works. */
	EXPECT64(start64(1, spin64) > 0, 1);
	EXPECT64(start64(0, forks64) > 0, 1);
	join64(0);
}

#define RW64 (UNIX64_PROT_READ | UNIX64_PROT_WRITE)
#define ANON64 (UNIX64_MAP_PRIVATE | UNIX64_MAP_ANONYMOUS)
#define FIXED64 (ANON64 | UNIX64_MAP_FIXED)

static int64_t map64(uintptr_t address, size_t size, unsigned int flags)
{
	return call64(UNIX64_SYS_MMAP, address, size, RW64, flags);
}

static void unmap64(uintptr_t address, size_t size)
{
	EXPECT64(call64(UNIX64_SYS_MUNMAP, address, size, 0, 0), 0);
}

static volatile unsigned char *region64;

static void pipe_read64(struct WORKER64 *worker)
{
	worker->result = call64(UNIX64_SYS_READ, (uintptr_t) pipe64[0], (uintptr_t) region64, 16, 0);
}

static void churns64(struct WORKER64 *worker)
{
	for (int i = 0; i < 150; i++) {
		const size_t size = 4096 * (size_t) (1 + (i * 7 + worker->index) % 40);
		int64_t place = map64(0, size, ANON64);
		volatile uint64_t *data = (volatile uint64_t *) place;

		EXPECT64(place > 0, 1);
		for (size_t at = 0; at < size / 8; at += 512) {
			EXPECT64(data[at], 0);
			data[at] = (uint64_t) worker->tid;
		}
		if (i % 16 == 0) { sleep64(0); }
		for (size_t at = 0; at < size / 8; at += 512) { EXPECT64(data[at], worker->tid); }
		unmap64((uintptr_t) place, size);
	}
}

/* Fill the region from a file over and over while others replace it. */
static void fills64(struct WORKER64 *worker)
{
	int64_t fd = call64(UNIX64_SYS_OPEN, (uintptr_t) "/boot/ioprobe", 0, 0, 0);

	EXPECT64(fd > 2, 1);
	while (__atomic_load_n(&ready64, __ATOMIC_ACQUIRE) == 0) {
		int64_t count = call64(UNIX64_SYS_PREAD, (uintptr_t) fd, (uintptr_t) region64, 8192, 0);

		EXPECT64(count == 8192 || count == -14, 1);
		worker->result += count == 8192;
	}
	EXPECT64(call64(UNIX64_SYS_CLOSE, (uintptr_t) fd, 0, 0, 0), 0);
}

/* A deep enough recursion leaves the mapped stack for its guard. */
static int descend64(int depth)
{
	volatile char frame[1024];

	frame[0] = (char) depth;
	return depth == 0 ? 0 : descend64(depth - 1) + frame[0];
}
static void overflows64(struct WORKER64 *worker) { worker->result = descend64(1000); }

static void maps64(void)
{
	static const unsigned char code[] = {
#ifdef __aarch64__
		0x40, 0x05, 0x80, 0x52, 0xc0, 0x03, 0x5f, 0xd6
#else
		0xb8, 42, 0, 0, 0, 0xc3
#endif
	};
	volatile unsigned char *data, *shared;
	int64_t place, pid;

	place = map64(0, 3 * 4096, ANON64);
	EXPECT64(place > 0, 1);
	data = (volatile unsigned char *) place;
	/* Code, once it is no longer writable. */
	for (size_t i = 0; i < sizeof(code); i++) { data[i] = code[i]; }
	EXPECT64(call64(UNIX64_SYS_MPROTECT, (uintptr_t) data, 4096,
		UNIX64_PROT_WRITE | UNIX64_PROT_EXEC, 0), -95);
	EXPECT64(call64(UNIX64_SYS_MPROTECT, (uintptr_t) data, 4096,
		UNIX64_PROT_READ | UNIX64_PROT_EXEC, 0), 0);
	EXPECT64(((int (*)(void)) (uintptr_t) data)(), 42);
	shared = (volatile unsigned char *) map64(0, 4096, UNIX64_MAP_SHARED | UNIX64_MAP_ANONYMOUS);
	EXPECT64((int64_t) (uintptr_t) shared > 0, 1);
	unmap64((uintptr_t) data + 2 * 4096, 4096);
	/* Each fault ends one child: read-only, gone, and a plain copy. */
	for (int kind = 0; kind < 3; kind++) {
		pid = call64(UNIX64_SYS_FORK, 0, 0, 0, 0);
		if (pid == 0) {
			shared[kind] = 5;
			data[4096] = 9;
			data[kind == 0 ? 0 : kind == 1 ? 2 * 4096 : 4097] = 1;
			stop64(0);
		}
		reap64(pid, kind == 2 ? 0 : UNIX64_SIGSEGV);
		EXPECT64(shared[kind], 5);
		EXPECT64(data[4096], 0);
	}
	unmap64((uintptr_t) data, 2 * 4096);
	unmap64((uintptr_t) shared, 4096);

	/* A read sleeps; its buffer goes, or something else comes there. */
	EXPECT64(call64(UNIX64_SYS_PIPE, (uintptr_t) pipe64, 0, 0, 0), 0);
	for (int kind = 0; kind < 2; kind++) {
		region64 = (volatile unsigned char *) map64(0, 4096, ANON64);
		EXPECT64(start64(0, pipe_read64) > 0, 1);
		sleep64(30);
		unmap64((uintptr_t) region64, 4096);
		if (kind == 1) {
			EXPECT64(map64((uintptr_t) region64, 4096, FIXED64), (int64_t) (uintptr_t) region64);
		}
		EXPECT64(call64(UNIX64_SYS_WRITE, (uintptr_t) pipe64[1], (uintptr_t) "old", 3, 0), 3);
		join64(0);
		EXPECT64(workers64[0].result, -14);
		if (kind == 1) {
			EXPECT64(region64[0], 0);
			unmap64((uintptr_t) region64, 4096);
		}
	}

	/* Mappings come and go in several threads, and forks copy them. */
	for (int i = 0; i < 6; i++) { EXPECT64(start64(i, churns64) > 0, 1); }
	for (int i = 0; i < 5; i++) {
		pid = call64(UNIX64_SYS_FORK, 0, 0, 0, 0);
		if (pid == 0) { stop64(3); }
		reap64(pid, 3 << 8);
	}
	for (int i = 0; i < 6; i++) { join64(i); }
	ready64 = 0;
	region64 = (volatile unsigned char *) map64(0, 8192, ANON64);
	EXPECT64(start64(0, fills64) > 0, 1);
	EXPECT64(start64(1, fills64) > 0, 1);
	for (int i = 0; i < 3000; i++) {
		if (i % 3 == 0) { unmap64((uintptr_t) region64, 8192); }
		EXPECT64(map64((uintptr_t) region64, 8192, FIXED64), (int64_t) (uintptr_t) region64);
		if (i % 100 == 0) { sleep64(10); }
	}
	ready64 = 1;
	join64(0);
	join64(1);
	EXPECT64(workers64[0].result > 0 && workers64[1].result > 0, 1);
	unmap64((uintptr_t) region64, 8192);

	/* The guard page stops a thread, not some other mapping. */
	pid = call64(UNIX64_SYS_FORK, 0, 0, 0, 0);
	if (pid == 0) {
		uintptr_t stack = (uintptr_t) map64(0, 65536 + 4096, ANON64);
		struct WORKER64 *worker = &workers64[0];

		EXPECT64(call64(UNIX64_SYS_MPROTECT, stack, 4096, 0, 0), 0);
		*worker = (struct WORKER64) {.self = worker, .body = overflows64};
		EXPECT64(call64(UNIX64_SYS_THREAD_CREATE, (uintptr_t) entry64, stack + 65536 + 4096,
			(uintptr_t) worker, (uintptr_t) worker) > 0, 1);
		join64(0);
		stop64(0);
	}
	reap64(pid, UNIX64_SIGSEGV);

	/* The limit, and that all of it comes back. */
	for (int i = 0; i < 20; i++) {
		place = map64(0, 32 << 20, ANON64);
		EXPECT64(place > 0, 1);
		EXPECT64(map64(0, (32 << 20) + 4096, ANON64), -12);
		unmap64((uintptr_t) place, 32 << 20);
	}
}

static int same64(const char *left, const char *right)
{
	while (*left != 0 && *left == *right) { left++; right++; }
	return *left == *right;
}

void exec_probe_entry64(uintptr_t argument, char **legacy_argv)
{
	const char *mode = ((char **) argument)[2];

	(void) legacy_argv;
	if (same64(mode, "run")) { run64(); }
	else if (same64(mode, "ends")) {
		EXPECT64(call64(UNIX64_SYS_PIPE, (uintptr_t) pipe64, 0, 0, 0), 0);
		ends64();
	} else if (same64(mode, "signals")) { signals64(); }
	else if (same64(mode, "files")) { files64(); }
	else if (same64(mode, "maps")) { maps64(); }
	else if (same64(mode, "alone")) { alone64(); }
	else if (same64(mode, "block")) {
		EXPECT64(call64(UNIX64_SYS_PIPE, (uintptr_t) pipe64, 0, 0, 0), 0);
		crowd64();
		message64(PROBE64 ": WAIT\n");
		read64(&workers64[0]);
	} else { stop64(98); }
	pass64(mode);
}
#endif
