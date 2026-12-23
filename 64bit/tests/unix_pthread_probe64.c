/* pthread of the real static mlibc. Every check runs in this one process or in
 * a child of it; the first failure ends it.
 */
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
#include <pthread.h>
#include <pwd.h>
#include <semaphore.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define THREADS64 4

static void require(int condition, int line, long value)
{
	if (condition) { return; }
	fprintf(stderr, "libc: FAIL pthread %d value %ld errno %d\n", line, value, errno);
	_exit(1);
}
#define REQUIRE(condition) require(!!(condition), __LINE__, 0)
#define EXPECT(call, wanted) do { \
	long result_ = (long) (call); \
	require(result_ == (long) (wanted), __LINE__, result_); \
} while (0)

static _Thread_local int private64 = 41;
static pthread_mutex_t mutex64 = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cond64 = PTHREAD_COND_INITIALIZER;
static volatile long counter64;
static sem_t gate64, done64;

static void nap64(int milliseconds) { EXPECT(usleep((useconds_t) milliseconds * 1000), 0); }

static struct timespec after64(clockid_t clock, long milliseconds)
{
	struct timespec time;

	EXPECT(clock_gettime(clock, &time), 0);
	time.tv_nsec += milliseconds % 1000 * 1000000;
	time.tv_sec += milliseconds / 1000 + time.tv_nsec / 1000000000;
	time.tv_nsec %= 1000000000;
	return time;
}

static int passed64(clockid_t clock, const struct timespec *time)
{
	struct timespec now;

	EXPECT(clock_gettime(clock, &now), 0);
	return now.tv_sec > time->tv_sec ||
		(now.tv_sec == time->tv_sec && now.tv_nsec >= time->tv_nsec);
}

static void start64(pthread_t *threads, int count, void *(*body)(void *))
{
	for (intptr_t i = 0; i < count; i++) {
		EXPECT(pthread_create(&threads[i], NULL, body, (void *) i), 0);
	}
}

static void finish64(pthread_t *threads, int count)
{
	for (int i = 0; i < count; i++) { EXPECT(pthread_join(threads[i], NULL), 0); }
}

static void child64(pid_t child, int expected)
{
	int status = -1;

	EXPECT(waitpid(child, &status, 0), child);
	EXPECT(status, expected);
}

/* Creation, results, thread-local data and what comes back afterwards. */

static void *own64(void *argument)
{
	EXPECT(private64, 41);
	private64 = (int) (intptr_t) argument;
	errno = private64 + 100;
	nap64(20);
	EXPECT(errno, private64 + 100);
	EXPECT(private64, (intptr_t) argument);
	return (void *) ((intptr_t) argument * 3);
}

static void *waits64(void *argument)
{
	EXPECT(sem_post(&done64), 0);
	while (sem_wait(&gate64) != 0) { EXPECT(errno, EINTR); }
	return argument;
}

static void *joins64(void *argument)
{
	void *result;

	EXPECT(sem_post(&done64), 0);
	EXPECT(pthread_join((pthread_t) argument, &result), 0);
	return result;
}

static void *nothing64(void *argument) { (void) sem_post(&done64); return argument; }
static void *leave64(void *argument) { pthread_exit(argument); }

static void lifetimes64(void)
{
	pthread_t threads[THREADS64], target, joiner, many[20];
	pthread_attr_t attributes;
	static _Alignas(16) char stack[32768];
	void *result;
	int count, error = 0;

	start64(threads, THREADS64, own64);
	for (intptr_t i = 0; i < THREADS64; i++) {
		EXPECT(pthread_join(threads[i], &result), 0);
		EXPECT(result, i * 3);
	}
	EXPECT(private64, 41);
	REQUIRE(pthread_equal(pthread_self(), pthread_self()));
	EXPECT(pthread_join(pthread_self(), NULL), EDEADLK);

	/* One thread may join, and none a detached one. */
	EXPECT(pthread_create(&target, NULL, waits64, (void *) 7), 0);
	EXPECT(pthread_create(&joiner, NULL, joins64, target), 0);
	EXPECT(sem_wait(&done64), 0); EXPECT(sem_wait(&done64), 0);
	nap64(30);
	EXPECT(pthread_join(target, NULL), EINVAL);
	EXPECT(pthread_detach(target), EINVAL);
	EXPECT(sem_post(&gate64), 0);
	EXPECT(pthread_join(joiner, &result), 0);
	EXPECT(result, 7);
	EXPECT(pthread_create(&target, NULL, waits64, NULL), 0);
	EXPECT(sem_wait(&done64), 0);
	EXPECT(pthread_detach(target), 0);
	EXPECT(pthread_join(target, NULL), EINVAL);
	EXPECT(sem_post(&gate64), 0);
	nap64(30);

	/* The limit, and that it is one of threads alive. */
	for (count = 0; count < 20; count++) {
		error = pthread_create(&many[count], NULL, waits64, NULL);
		if (error != 0) { break; }
	}
	EXPECT(error, EAGAIN); EXPECT(count, 15);
	for (int i = 0; i < count; i++) { EXPECT(sem_post(&gate64), 0); }
	finish64(many, count);
	while (sem_trywait(&done64) == 0) { }
	EXPECT(errno, EAGAIN);

	/* Leaking stacks or TCBs would run out of memory long before the end. */
	EXPECT(pthread_attr_init(&attributes), 0);
	EXPECT(pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED), 0);
	for (intptr_t i = 0; i < 900; i++) {
		int kind = i % 3;

		error = pthread_create(&target, kind == 0 ? &attributes : NULL, nothing64, (void *) i);
		/* Earlier detached ones may still be on their way out. */
		if (error == EAGAIN) { nap64(10); i--; continue; }
		EXPECT(error, 0);
		if (kind == 1) { EXPECT(pthread_detach(target), 0); }
		if (kind == 2) { EXPECT(pthread_join(target, &result), 0); EXPECT(result, i); }
	}
	for (int i = 0; i < 900; i++) { EXPECT(sem_wait(&done64), 0); }
	EXPECT(pthread_attr_destroy(&attributes), 0);

	EXPECT(pthread_attr_init(&attributes), 0);
	EXPECT(pthread_attr_setstacksize(&attributes, 100), EINVAL);
	EXPECT(pthread_attr_setstack(&attributes, stack, sizeof(stack)), 0);
	for (int i = 0; i < 3; i++) {
		EXPECT(pthread_create(&target, &attributes, leave64, stack), 0);
		EXPECT(pthread_join(target, &result), 0);
		REQUIRE(result == stack);
	}
	EXPECT(pthread_attr_setstack(&attributes, NULL, (size_t) 1 << 30), 0);
	EXPECT(pthread_create(&target, &attributes, leave64, NULL), EAGAIN);
}

/* Mutexes, condition variables and semaphores. */

static void *count64(void *argument)
{
	for (int i = 0; i < 20000; i++) {
		long seen;

		EXPECT(pthread_mutex_lock(&mutex64), 0);
		seen = counter64;
		if (i % 64 == 0) { for (volatile int spin = 0; spin < 200; spin++) { } }
		counter64 = seen + 1;
		EXPECT(pthread_mutex_unlock(&mutex64), 0);
	}
	return argument;
}

static pthread_mutex_t checked64;

static void *intrude64(void *argument)
{
	struct timespec time = after64(CLOCK_REALTIME, 50), bad = {0, 1000000000};

	EXPECT(pthread_mutex_unlock(&checked64), EPERM);
	EXPECT(pthread_mutex_trylock(&checked64), EBUSY);
	EXPECT(pthread_mutex_timedlock(&checked64, &bad), EINVAL);
	EXPECT(pthread_mutex_timedlock(&checked64, &time), ETIMEDOUT);
	REQUIRE(passed64(CLOCK_REALTIME, &time));
	EXPECT(sem_post(&done64), 0);
	time = after64(CLOCK_REALTIME, 20000);
	EXPECT(pthread_mutex_timedlock(&checked64, &time), 0);
	EXPECT(pthread_mutex_unlock(&checked64), 0);
	return argument;
}

static void mutexes64(void)
{
	pthread_t threads[THREADS64];
	pthread_mutexattr_t attributes;
	struct timespec time;

	counter64 = 0;
	start64(threads, THREADS64, count64);
	finish64(threads, THREADS64);
	EXPECT(counter64, THREADS64 * 20000);

	EXPECT(pthread_mutex_lock(&mutex64), 0);
	EXPECT(pthread_mutex_trylock(&mutex64), EBUSY);
	EXPECT(pthread_mutex_destroy(&mutex64), EBUSY);
	time = after64(CLOCK_REALTIME, 30);
	EXPECT(pthread_mutex_timedlock(&mutex64, &time), ETIMEDOUT);
	EXPECT(pthread_mutex_unlock(&mutex64), 0);

	EXPECT(pthread_mutexattr_init(&attributes), 0);
	for (int recursive = 0; recursive < 2; recursive++) {
		EXPECT(pthread_mutexattr_settype(&attributes,
			recursive ? PTHREAD_MUTEX_RECURSIVE : PTHREAD_MUTEX_ERRORCHECK), 0);
		EXPECT(pthread_mutex_init(&checked64, &attributes), 0);
		EXPECT(pthread_mutex_unlock(&checked64), EPERM);
		EXPECT(pthread_mutex_lock(&checked64), 0);
		EXPECT(pthread_mutex_lock(&checked64), recursive ? 0 : EDEADLK);
		EXPECT(pthread_create(&threads[0], NULL, intrude64, NULL), 0);
		EXPECT(sem_wait(&done64), 0);
		nap64(20);
		if (recursive) { EXPECT(pthread_mutex_unlock(&checked64), 0); }
		EXPECT(pthread_mutex_trylock(&checked64), recursive ? 0 : EBUSY);
		if (recursive) { EXPECT(pthread_mutex_unlock(&checked64), 0); }
		EXPECT(pthread_mutex_unlock(&checked64), 0);
		EXPECT(pthread_join(threads[0], NULL), 0);
		EXPECT(pthread_mutex_destroy(&checked64), 0);
	}
	EXPECT(pthread_mutexattr_setpshared(&attributes, PTHREAD_PROCESS_SHARED), 0);
	EXPECT(pthread_mutex_init(&checked64, &attributes), ENOTSUP);
	EXPECT(pthread_mutexattr_init(&attributes), 0);
	EXPECT(pthread_mutexattr_setrobust(&attributes, PTHREAD_MUTEX_ROBUST), 0);
	EXPECT(pthread_mutex_init(&checked64, &attributes), ENOTSUP);
}

static int queue64[4], used64, taken64;
static pthread_cond_t space64 = PTHREAD_COND_INITIALIZER;

static void *produce64(void *argument)
{
	for (int i = 0; i < 2000; i++) {
		EXPECT(pthread_mutex_lock(&mutex64), 0);
		while (used64 == 4) { EXPECT(pthread_cond_wait(&space64, &mutex64), 0); }
		queue64[used64++] = i;
		EXPECT(pthread_cond_signal(&cond64), 0);
		EXPECT(pthread_mutex_unlock(&mutex64), 0);
	}
	return argument;
}

static void *consume64(void *argument)
{
	for (int i = 0; i < 2000; i++) {
		EXPECT(pthread_mutex_lock(&mutex64), 0);
		while (used64 == 0) { EXPECT(pthread_cond_wait(&cond64, &mutex64), 0); }
		counter64 += queue64[--used64];
		taken64++;
		EXPECT(pthread_cond_signal(&space64), 0);
		EXPECT(pthread_mutex_unlock(&mutex64), 0);
	}
	return argument;
}

static void conditions64(void)
{
	static const clockid_t clocks[] = {CLOCK_REALTIME, CLOCK_MONOTONIC};
	pthread_t producers[2], consumers[2];
	pthread_condattr_t attributes;
	pthread_cond_t cond;

	counter64 = 0;
	start64(producers, 2, produce64);
	start64(consumers, 2, consume64);
	finish64(producers, 2);
	finish64(consumers, 2);
	EXPECT(counter64, 2L * 1999 * 1000); EXPECT(taken64, 4000);

	EXPECT(pthread_condattr_init(&attributes), 0);
	EXPECT(pthread_mutex_lock(&mutex64), 0);
	for (int i = 0; i < 2; i++) {
		struct timespec time, bad = {0, -1};
		int error;

		EXPECT(pthread_condattr_setclock(&attributes, clocks[i]), 0);
		EXPECT(pthread_cond_init(&cond, &attributes), 0);
		EXPECT(pthread_cond_timedwait(&cond, &mutex64, &bad), EINVAL);
		time = after64(clocks[i], 60);
		do { error = pthread_cond_timedwait(&cond, &mutex64, &time); } while (error == 0);
		EXPECT(error, ETIMEDOUT);
		REQUIRE(passed64(clocks[i], &time));
		EXPECT(pthread_mutex_trylock(&mutex64), EBUSY);
		EXPECT(pthread_cond_timedwait(&cond, &mutex64, &time), ETIMEDOUT);
		EXPECT(pthread_cond_destroy(&cond), 0);
	}
	EXPECT(pthread_mutex_unlock(&mutex64), 0);
	EXPECT(pthread_condattr_setpshared(&attributes, PTHREAD_PROCESS_SHARED), 0);
	EXPECT(pthread_cond_init(&cond, &attributes), ENOTSUP);
}

static void *post64(void *argument)
{
	for (int i = 0; i < 20000; i++) { EXPECT(sem_post(&gate64), 0); }
	return argument;
}

static void *take64(void *argument)
{
	for (int i = 0; i < 20000; i++) { EXPECT(sem_wait(&gate64), 0); }
	return argument;
}

static void semaphores64(void)
{
	pthread_t posters[THREADS64], takers[THREADS64];
	struct timespec time;
	int value = -1;

	/* A post that got lost leaves somebody waiting for good. */
	start64(takers, THREADS64, take64);
	start64(posters, THREADS64, post64);
	finish64(posters, THREADS64);
	finish64(takers, THREADS64);
	EXPECT(sem_getvalue(&gate64, &value), 0); EXPECT(value, 0);
	time = after64(CLOCK_REALTIME, 50);
	EXPECT(sem_timedwait(&gate64, &time), -1); EXPECT(errno, ETIMEDOUT);
	REQUIRE(passed64(CLOCK_REALTIME, &time));
	EXPECT(sem_post(&gate64), 0);
	EXPECT(sem_timedwait(&gate64, &time), 0);
	EXPECT(sem_trywait(&gate64), -1); EXPECT(errno, EAGAIN);
}

static pthread_rwlock_t shared64 = PTHREAD_RWLOCK_INITIALIZER;

static void *write64(void *argument)
{
	EXPECT(sem_post(&done64), 0);
	EXPECT(pthread_rwlock_wrlock(&shared64), 0);
	counter64 = 5;
	EXPECT(pthread_rwlock_unlock(&shared64), 0);
	return argument;
}

static void readers64(void)
{
	pthread_t writer;

	EXPECT(pthread_rwlock_rdlock(&shared64), 0);
	EXPECT(pthread_rwlock_rdlock(&shared64), 0);
	counter64 = 0;
	EXPECT(pthread_create(&writer, NULL, write64, NULL), 0);
	EXPECT(sem_wait(&done64), 0);
	nap64(30);
	EXPECT(pthread_rwlock_unlock(&shared64), 0);
	nap64(30);
	EXPECT(counter64, 0);
	EXPECT(pthread_rwlock_unlock(&shared64), 0);
	EXPECT(pthread_join(writer, NULL), 0);
	EXPECT(counter64, 5);
	EXPECT(pthread_rwlock_trywrlock(&shared64), 0);
	EXPECT(pthread_rwlock_unlock(&shared64), 0);
}

/* pthread_once and keys. */

static pthread_once_t once64 = PTHREAD_ONCE_INIT;
static pthread_key_t key64, dead64;
static int destroyed64;

static void setup64(void) { nap64(30); counter64++; }

static void destroy64(void *value)
{
	EXPECT(pthread_getspecific(key64), 0);
	(void) __atomic_fetch_add(&destroyed64, 1, __ATOMIC_RELAXED);
	/* Set again, so it is called again. */
	if (value == &destroyed64) { EXPECT(pthread_setspecific(key64, &key64), 0); }
}

static void *keep64(void *argument)
{
	EXPECT(pthread_once(&once64, setup64), 0);
	EXPECT(counter64, 1);
	EXPECT(pthread_getspecific(key64), 0);
	EXPECT(pthread_setspecific(key64, argument ? (void *) &destroyed64 : (void *) &key64), 0);
	EXPECT(pthread_setspecific(dead64, &dead64), 0);
	EXPECT(sem_post(&done64), 0);
	EXPECT(sem_wait(&gate64), 0);
	return NULL;
}

static void keys64(void)
{
	pthread_t threads[THREADS64];

	counter64 = 0;
	EXPECT(pthread_key_create(&key64, destroy64), 0);
	EXPECT(pthread_key_create(&dead64, destroy64), 0);
	start64(threads, THREADS64, keep64);
	for (int i = 0; i < THREADS64; i++) { EXPECT(sem_wait(&done64), 0); }
	EXPECT(pthread_key_delete(dead64), 0);
	EXPECT(pthread_setspecific(dead64, &dead64), EINVAL);
	for (int i = 0; i < THREADS64; i++) { EXPECT(sem_post(&gate64), 0); }
	finish64(threads, THREADS64);
	EXPECT(destroyed64, THREADS64 + THREADS64 - 1);
	EXPECT(pthread_key_delete(key64), 0);
}

/* Signals, fork and the end of a process. */

static _Thread_local volatile sig_atomic_t caught64;

static void catch64(int number) { caught64 = number; }

static void *target64(void *argument)
{
	EXPECT(sem_post(&done64), 0);
	while (caught64 == 0) { (void) usleep(1000); }
	EXPECT(caught64, SIGUSR1);
	caught64 = 0;
	/* raise() is for this thread and done when it returns. */
	EXPECT(raise(SIGUSR1), 0);
	EXPECT(caught64, SIGUSR1);
	return argument;
}

static void *work64(void *argument)
{
	/* nanosleep may be cut short; this only has to take a while. */
	(void) usleep(50000);
	(void) write((int) (intptr_t) argument, "w", 1);
	return NULL;
}

static int end64;
static void ended64(void) { (void) write(end64, "e", 1); }

static void *exits64(void *argument) { nap64(20); exit((int) (intptr_t) argument); }

/* Page by page down to the guard. */
static void *overflows64(void *argument)
{
	volatile char *down = (volatile char *) __builtin_frame_address(0);

	for (int page = 1; page < 1000; page++) { down[-page * 4096] = 1; }
	return argument;
}

static char order64[16];

static void note64(char letter) { order64[strlen(order64)] = letter; }
static void before_a64(void) { note64('a'); EXPECT(pthread_mutex_lock(&checked64), 0); }
static void before_b64(void) { note64('b'); }
static void parent_a64(void) { note64('A'); EXPECT(pthread_mutex_unlock(&checked64), 0); }
static void parent_b64(void) { note64('B'); }
static void child_a64(void) { note64('1'); EXPECT(pthread_mutex_unlock(&checked64), 0); }
static void child_b64(void) { note64('2'); }

static void *register64(void *argument)
{
	EXPECT(pthread_atfork(before_a64, parent_a64, child_a64), 0);
	EXPECT(pthread_atfork(before_b64, parent_b64, child_b64), 0);
	return argument;
}

static void *forks64(void *argument)
{
	pid_t child = fork();

	if (child == 0) {
		pthread_t threads[THREADS64];

		REQUIRE(strcmp(order64, "ba12") == 0);
		/* The copy is a full process: locks, threads and signals work. */
		EXPECT(pthread_mutex_lock(&checked64), 0);
		EXPECT(pthread_mutex_unlock(&checked64), 0);
		counter64 = 0;
		start64(threads, THREADS64, count64);
		finish64(threads, THREADS64);
		EXPECT(counter64, THREADS64 * 20000);
		EXPECT(pthread_kill(pthread_self(), SIGUSR1), 0);
		EXPECT(caught64, SIGUSR1);
		_exit(9);
	}
	REQUIRE(child > 0 && strcmp(order64, "baAB") == 0);
	child64(child, 9 << 8);
	return argument;
}

static void processes64(void)
{
	struct sigaction action = {.sa_handler = catch64};
	pthread_mutexattr_t attributes;
	pthread_t thread;
	int ends[2];
	char bytes[8];
	pid_t child;

	EXPECT(sigemptyset(&action.sa_mask), 0);
	EXPECT(sigaction(SIGUSR1, &action, NULL), 0);
	EXPECT(pthread_create(&thread, NULL, target64, NULL), 0);
	EXPECT(sem_wait(&done64), 0);
	EXPECT(pthread_kill(thread, 0), 0);
	EXPECT(pthread_kill(thread, SIGUSR1), 0);
	EXPECT(pthread_join(thread, NULL), 0);
	EXPECT(caught64, 0);

	EXPECT(pthread_mutexattr_init(&attributes), 0);
	EXPECT(pthread_mutexattr_settype(&attributes, PTHREAD_MUTEX_ERRORCHECK), 0);
	EXPECT(pthread_mutex_init(&checked64, &attributes), 0);
	EXPECT(pthread_create(&thread, NULL, register64, NULL), 0);
	EXPECT(pthread_join(thread, NULL), 0);
	EXPECT(pthread_create(&thread, NULL, forks64, NULL), 0);
	EXPECT(pthread_join(thread, NULL), 0);

	/* Threads go on without the first one; the last one ends it like exit(0). */
	EXPECT(pipe(ends), 0);
	child = fork();
	if (child == 0) {
		end64 = ends[1];
		EXPECT(atexit(ended64), 0);
		EXPECT(pthread_create(&thread, NULL, work64, (void *) (intptr_t) ends[1]), 0);
		pthread_exit(NULL);
	}
	child64(child, 0);
	EXPECT(read(ends[0], bytes, sizeof(bytes)), 2);
	REQUIRE(memcmp(bytes, "we", 2) == 0);
	EXPECT(close(ends[0]), 0); EXPECT(close(ends[1]), 0);

	child = fork();
	if (child == 0) {
		EXPECT(pthread_create(&thread, NULL, exits64, (void *) 3), 0);
		for (;;) { (void) pause(); }
	}
	child64(child, 3 << 8);

	child = fork();
	if (child == 0) {
		EXPECT(pthread_create(&thread, NULL, overflows64, NULL), 0);
		(void) pthread_join(thread, NULL);
		_exit(1);
	}
	child64(child, SIGSEGV);
}

/* Cancellation at each kind of point, and only there. */

static pthread_cond_t never64 = PTHREAD_COND_INITIALIZER;
static int ends64[2], cleaned64;
static pthread_t sleeper64;

static void cleanup64(void *mutex)
{
	/* What was locked around the wait is locked here. */
	if (mutex != NULL) { EXPECT(pthread_mutex_unlock(mutex), 0); }
	cleaned64++;
}

static void *cancelled64(void *argument)
{
	intptr_t kind = (intptr_t) argument;
	struct timespec time = after64(CLOCK_REALTIME, 100000);
	struct pollfd file = {.fd = ends64[0], .events = POLLIN};
	int status;
	char byte;

	pthread_cleanup_push(cleanup64, kind == 1 || kind == 2 ? &checked64 : NULL);
	EXPECT(pthread_setspecific(key64, &kind), 0);
	if (kind == 1 || kind == 2) { EXPECT(pthread_mutex_lock(&checked64), 0); }
	EXPECT(sem_post(&done64), 0);
	for (;;) {
		switch (kind) {
		case 0: (void) read(ends64[0], &byte, 1); break;
		case 1: (void) pthread_cond_wait(&never64, &checked64); break;
		case 2: (void) pthread_cond_timedwait(&never64, &checked64, &time); break;
		case 3: (void) sem_wait(&gate64); break;
		case 4: (void) sem_timedwait(&gate64, &time); break;
		case 5: (void) pthread_join(sleeper64, NULL); break;
		case 6: (void) sleep(100); break;
		case 7: (void) poll(&file, 1, -1); break;
		case 8: (void) waitpid(-1, &status, 0); break;
		case 9: (void) pause(); break;
		default: pthread_testcancel(); break;
		}
	}
	pthread_cleanup_pop(0);
	return NULL;
}

static void *stubborn64(void *argument)
{
	int state = -1;
	char byte = 0;

	EXPECT(pthread_setcanceltype(PTHREAD_CANCEL_ASYNCHRONOUS, NULL), ENOTSUP);
	EXPECT(pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &state), 0);
	EXPECT(state, PTHREAD_CANCEL_ENABLE);
	EXPECT(sem_post(&done64), 0);
	EXPECT(read(ends64[0], &byte, 1), 1);
	EXPECT(byte, 'a');
	pthread_testcancel();
	EXPECT(pthread_setcancelstate(PTHREAD_CANCEL_ENABLE, NULL), 0);
	counter64 = 1;
	/* It is due before the call, which must not take the byte. */
	(void) read(ends64[0], &byte, 1);
	counter64 = 2;
	return argument;
}

/* Never lost, whatever it strikes: another handler, one that restarts the
 * call, the way into the call or the way out of it.
 */
static void *harried64(void *argument)
{
	(void) argument;
	EXPECT(sem_post(&done64), 0);
	for (;;) {
		(void) read(ends64[0], &(char) {0}, 1);
		for (volatile int spin = 0; spin < 50; spin++) { }
	}
	return NULL;
}

/* A byte that was written is counted: no effect is lost to a cancellation. */
static void *counts64(void *argument)
{
	EXPECT(sem_post(&done64), 0);
	for (;;) {
		if (write(ends64[1], "x", 1) == 1) { counter64++; }
	}
	return argument;
}

static void *prints64(void *argument)
{
	EXPECT(sem_post(&done64), 0);
	for (;;) {
		REQUIRE(fputs("line\n", argument) >= 0 && fflush(argument) == 0);
		pthread_testcancel();
	}
	return NULL;
}

static void cancel64(pthread_t thread)
{
	void *result = NULL;

	EXPECT(pthread_cancel(thread), 0);
	EXPECT(pthread_join(thread, &result), 0);
	REQUIRE(result == PTHREAD_CANCELED);
}

static void forget64(void *value) { (void) value; destroyed64++; }

static void cancellation64(void)
{
	struct sigaction action = {.sa_handler = catch64, .sa_flags = SA_RESTART};
	char bytes[512];
	pthread_t thread;
	pid_t child;
	FILE *file;

	EXPECT(pipe(ends64), 0);
	EXPECT(pthread_key_create(&key64, forget64), 0);
	EXPECT(pthread_create(&sleeper64, NULL, waits64, NULL), 0);
	EXPECT(sem_wait(&done64), 0);
	child = fork();
	if (child == 0) { for (;;) { (void) pause(); } }
	cleaned64 = destroyed64 = 0;
	for (intptr_t kind = 0; kind <= 10; kind++) {
		if (kind == 3) {
			/* Now the thread to join is the only one at the gate. */
			EXPECT(sem_post(&gate64), 0);
			EXPECT(pthread_join(sleeper64, NULL), 0);
		}
		if (kind == 5) {
			EXPECT(pthread_create(&sleeper64, NULL, cancelled64, (void *) 9), 0);
			EXPECT(sem_wait(&done64), 0);
		}
		EXPECT(pthread_create(&thread, NULL, cancelled64, (void *) kind), 0);
		EXPECT(sem_wait(&done64), 0);
		nap64(kind == 0 ? 0 : 20);
		cancel64(thread);
		if (kind == 5) { cancel64(sleeper64); }
	}
	EXPECT(cleaned64, 12); EXPECT(destroyed64, 12);
	EXPECT(kill(child, SIGKILL), 0);
	child64(child, SIGKILL);

	EXPECT(pthread_create(&thread, NULL, stubborn64, NULL), 0);
	EXPECT(sem_wait(&done64), 0);
	EXPECT(pthread_cancel(thread), 0);
	nap64(20);
	EXPECT(write(ends64[1], "ab", 2), 2);
	EXPECT(pthread_join(thread, NULL), 0);
	EXPECT(counter64, 1);
	EXPECT(read(ends64[0], bytes, sizeof(bytes)), 1);
	EXPECT(bytes[0], 'b');

	EXPECT(sigaction(SIGUSR1, &action, NULL), 0);
	for (int i = 0; i < 200; i++) {
		EXPECT(pthread_create(&thread, NULL, harried64, NULL), 0);
		EXPECT(sem_wait(&done64), 0);
		for (volatile int spin = 0; spin < i * 100; spin++) { }
		if (i % 2) { EXPECT(pthread_kill(thread, SIGUSR1), 0); }
		if (i % 8 == 0) { nap64(10); }
		cancel64(thread);
	}
	for (int i = 0; i < 30; i++) {
		long total = 0;

		counter64 = 0;
		EXPECT(pthread_create(&thread, NULL, counts64, NULL), 0);
		EXPECT(sem_wait(&done64), 0);
		for (volatile int spin = 0; spin < i * 1000; spin++) { }
		cancel64(thread);
		EXPECT(fcntl(ends64[0], F_SETFL, O_NONBLOCK), 0);
		for (ssize_t got; (got = read(ends64[0], bytes, sizeof(bytes))) > 0; ) { total += got; }
		EXPECT(total, counter64);
	}

	file = fopen("/tmp/cancel", "w+");
	REQUIRE(file != NULL);
	for (int i = 0; i < 20; i++) {
		EXPECT(pthread_create(&thread, NULL, prints64, file), 0);
		EXPECT(sem_wait(&done64), 0);
		cancel64(thread);
		REQUIRE(fputs("line\n", file) >= 0);
	}
	rewind(file);
	while (fgets(bytes, sizeof(bytes), file) != NULL) { EXPECT(strcmp(bytes, "line\n"), 0); }
	EXPECT(fclose(file), 0);
	EXPECT(close(ends64[0]), 0); EXPECT(close(ends64[1]), 0);
	EXPECT(pthread_key_delete(key64), 0);
}

/* Memory and stdio from several threads. */

static FILE *file64;

static void *busy64(void *argument)
{
	unsigned char *blocks[16] = {NULL}, fill = (unsigned char) (1 + (intptr_t) argument);
	size_t sizes[16] = {0};

	for (unsigned int i = 0; i < 3000; i++) {
		unsigned int slot = i * 7 % 16;

		for (size_t at = 0; at < sizes[slot]; at += 61) { EXPECT(blocks[slot][at], fill); }
		free(blocks[slot]);
		sizes[slot] = 1 + i * 131 % (i % 50 == 0 ? 40000 : 900);
		blocks[slot] = malloc(sizes[slot]);
		REQUIRE(blocks[slot] != NULL);
		memset(blocks[slot], fill, sizes[slot]);
		if (i % 30 == 0) { REQUIRE(fprintf(file64, "%d:%04u\n", (int) fill, i) == 7); }
	}
	for (int slot = 0; slot < 16; slot++) { free(blocks[slot]); }
	return NULL;
}

/* Running out is an error for the caller, and nothing else is lost. */
static void exhaustion64(void)
{
	size_t *blocks = NULL, *next, *kept = malloc(3000000);
	int count = 0;

	REQUIRE(kept != NULL);
	kept[0] = kept[374999] = 77;
	while ((next = malloc(2000000)) != NULL) { next[0] = (size_t) blocks; blocks = next; count++; }
	EXPECT(errno, ENOMEM);
	REQUIRE(count > 20);
	errno = 0;
	REQUIRE(realloc(kept, 40000000) == NULL && errno == ENOMEM);
	REQUIRE(kept[0] == 77 && kept[374999] == 77);
	for (; blocks != NULL; blocks = next) { next = (size_t *) blocks[0]; free(blocks); }
	kept = realloc(kept, 40000000);
	REQUIRE(kept != NULL && kept[0] == 77 && kept[374999] == 77);
	free(kept);
	REQUIRE(malloc(SIZE_MAX) == NULL && realloc(NULL, SIZE_MAX - 5000) == NULL);
	errno = 0;
	REQUIRE(calloc(SIZE_MAX / 2, 3) == NULL && errno == ENOMEM);
	EXPECT(posix_memalign((void **) &next, 64, SIZE_MAX), ENOMEM);
	EXPECT(posix_memalign((void **) &next, 4096, 100), 0);
	EXPECT((uintptr_t) next % 4096, 0);
	free(next);
}

static void shared_memory64(void)
{
	pthread_t threads[THREADS64];
	unsigned int next[THREADS64 + 1] = {0}, who, number;
	char *map, line[16];

	file64 = fopen("/tmp/lines", "w+");
	REQUIRE(file64 != NULL);
	start64(threads, THREADS64, busy64);
	finish64(threads, THREADS64);
	rewind(file64);
	while (fgets(line, sizeof(line), file64) != NULL) {
		EXPECT(sscanf(line, "%u:%u", &who, &number), 2);
		REQUIRE(who >= 1 && who <= THREADS64 && number == next[who]);
		next[who] += 30;
	}
	for (int i = 1; i <= THREADS64; i++) { EXPECT(next[i], 3000); }
	EXPECT(fclose(file64), 0);

	map = mmap(NULL, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	REQUIRE(map != MAP_FAILED && map[8191] == 0);
	EXPECT(mprotect(map, 4096, PROT_READ), 0);
	map[4096] = 1;
	EXPECT(munmap(map, 8192), 0);
	REQUIRE(mmap(NULL, 4096, PROT_READ, MAP_PRIVATE, 0, 0) == MAP_FAILED);
	EXPECT(errno, ENODEV);
	exhaustion64();
}

/* Streams share a list, which fflush(NULL) walks. */
static void *streams_of64(void *argument)
{
	char memory[16] = "";

	/* Opening a file reads the disk, so most are in memory. */
	for (int i = 0; i < 4000; i++) {
		FILE *stream = i % 100 == 0 ? fopen("/dev/null", "w") :
			fmemopen(memory, sizeof(memory), "w");

		REQUIRE(stream != NULL && fputc(0xe9, stream) == 0xe9);
		if (argument != NULL && i % 8 == 0) { EXPECT(fflush(NULL), 0); }
		EXPECT(fclose(stream), 0);
		REQUIRE(i % 100 == 0 || memory[0] == (char) 0xe9);
		memory[0] = 0;
	}
	return NULL;
}

static void streams64(void)
{
	pthread_t threads[4];

	for (intptr_t i = 0; i < 4; i++) {
		EXPECT(pthread_create(&threads[i], NULL, streams_of64, (void *) (i & 1)), 0);
	}
	for (int i = 0; i < 4; i++) { EXPECT(pthread_join(threads[i], NULL), 0); }
}

/* Each looks up its own user, over and over, in the same file. */
static void *looks_up64(void *argument)
{
	int last = argument != NULL;
	const char *name = last ? "last" : "root";
	struct passwd user, *found;
	struct group group, *team;
	char room[256];

	for (int i = 0; i < 100; i++) {
		EXPECT(getpwnam_r(name, &user, room, sizeof(room), &found), 0);
		REQUIRE(found == &user && user.pw_uid == (last ? 1004U : 0U));
		REQUIRE(strcmp(user.pw_name, name) == 0);
		EXPECT(getgrgid_r(last ? 2000 : 0, &group, room, sizeof(room), &team), 0);
		REQUIRE(team == &group && strcmp(group.gr_name, last ? "team" : "root") == 0);
	}
	return NULL;
}

static void accounts64(void)
{
	pthread_t threads[4];

	for (intptr_t i = 0; i < 4; i++) {
		EXPECT(pthread_create(&threads[i], NULL, looks_up64, (void *) (i & 1)), 0);
	}
	for (int i = 0; i < 4; i++) { EXPECT(pthread_join(threads[i], NULL), 0); }
}

int main(void)
{
	static void (*const parts[])(void) = {
		lifetimes64, mutexes64, conditions64, semaphores64, readers64, keys64,
		processes64, cancellation64, shared_memory64, streams64,
		accounts64,
	};
	static const char *const names[] = {
		"lifetimes", "mutexes", "conditions", "semaphores", "readers", "keys",
		"processes", "cancellation", "memory", "streams",
		"accounts",
	};

	EXPECT(sem_init(&gate64, 0, 0), 0);
	EXPECT(sem_init(&done64, 0, 0), 0);
	for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
		parts[i]();
		printf("libc: PTHREAD %s\n", names[i]);
		EXPECT(fflush(stdout), 0);
	}
	puts("libc: PTHREAD PASS");
	return 0;
}
