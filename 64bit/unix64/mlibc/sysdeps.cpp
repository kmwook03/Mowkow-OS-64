/* mlibc 6.3.1 adapter. No Linux gate and no legacy CRT dependencies. */
#include <dirent.h>
#include <errno.h>
#include <limits.h>
#include <mlibc/all-sysdeps.hpp>
#include <mlibc/thread.hpp>
#include <mowkow/syscall64.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <termios.h>

namespace {
int64_t call(uint64_t number, uint64_t a = 0, uint64_t b = 0, uint64_t c = 0,
	uint64_t d = 0)
{
	return unix64_syscall6(number, a, b, c, d, 0, 0);
}

int rounded_size(size_t size, size_t *rounded)
{
	if (!size || size > SIZE_MAX - (UNIX64_PAGE_SIZE - 1)) { return EINVAL; }
	*rounded = (size + UNIX64_PAGE_SIZE - 1) & ~(size_t) (UNIX64_PAGE_SIZE - 1);
	return 0;
}

/* The wire uses the same signal numbers, how values and flag bits. */
static_assert(SIGCHLD == UNIX64_SIGCHLD && SIGCONT == UNIX64_SIGCONT &&
	SIGTTOU == UNIX64_SIGTTOU && SIGWINCH == UNIX64_SIGWINCH &&
	SIGUSR1 == UNIX64_SIGUSR1 && SIGBUS == UNIX64_SIGBUS);
static_assert(SIG_UNBLOCK == UNIX64_SIG_UNBLOCK && SIG_SETMASK == UNIX64_SIG_SETMASK);
static_assert(SA_RESTART == UNIX64_SA_RESTART && SA_NOCLDSTOP == UNIX64_SA_NOCLDSTOP &&
	SA_NOCLDWAIT == UNIX64_SA_NOCLDWAIT && SA_NODEFER == UNIX64_SA_NODEFER &&
	SA_RESETHAND == UNIX64_SA_RESETHAND);
constexpr unsigned long SA_ALL64 = SA_RESTART | SA_NOCLDSTOP | SA_NOCLDWAIT |
	SA_NODEFER | SA_RESETHAND;

/* As are termios bits, control characters and the window size. */
static_assert(ICRNL == UNIX64_ICRNL && IXON == UNIX64_IXON && IUTF8 == UNIX64_IUTF8 &&
	IXANY == UNIX64_IXANY && IXOFF == UNIX64_IXOFF && INLCR == UNIX64_INLCR &&
	IGNCR == UNIX64_IGNCR && OPOST == UNIX64_OPOST && ONLCR == UNIX64_ONLCR);
static_assert(ISIG == UNIX64_ISIG && ICANON == UNIX64_ICANON && ECHO == UNIX64_ECHO &&
	ECHOE == UNIX64_ECHOE && ECHOK == UNIX64_ECHOK && ECHONL == UNIX64_ECHONL &&
	NOFLSH == UNIX64_NOFLSH && TOSTOP == UNIX64_TOSTOP && ECHOCTL == UNIX64_ECHOCTL &&
	IEXTEN == UNIX64_IEXTEN && CS8 == UNIX64_CS8 && CREAD == UNIX64_CREAD &&
	CBAUD == UNIX64_CBAUD && B38400 == UNIX64_B38400);
static_assert(VINTR == UNIX64_VINTR && VQUIT == UNIX64_VQUIT && VERASE == UNIX64_VERASE &&
	VKILL == UNIX64_VKILL && VEOF == UNIX64_VEOF && VTIME == UNIX64_VTIME &&
	VMIN == UNIX64_VMIN && VSTART == UNIX64_VSTART && VSTOP == UNIX64_VSTOP &&
	VSUSP == UNIX64_VSUSP && VEOL == UNIX64_VEOL && NCCS == UNIX64_NCCS);
static_assert(TCSAFLUSH == UNIX64_TCSAFLUSH && TCIOFLUSH == UNIX64_TCIOFLUSH &&
	TCOOFF == UNIX64_TCOOFF && TCION == UNIX64_TCION &&
	sizeof(struct winsize) == sizeof(UNIX_WINSIZE64));

template<typename T> int tty_control64(int fd, int operation, T argument)
{
	return unix64_result_errno(call(UNIX64_SYS_TTY_CONTROL, fd, operation, (uintptr_t) argument));
}

/* Signals beyond 32 do not exist here, so their set bits are dropped. */
uint32_t signal_set64(const sigset_t *set) { return (uint32_t) set->sig[0]; }

void signal_unpack64(sigset_t *set, uint32_t wire)
{
	memset(set, 0, sizeof(*set));
	set->sig[0] = wire;
}
}

/* A handler returns here with its entry stack pointer. */
extern "C" void mowkow_signal_restorer64(void);
__asm__ (".text\n.globl mowkow_signal_restorer64\nmowkow_signal_restorer64:\n"
#ifdef __aarch64__
	"mov x8, #0x114\nsvc #0\nbrk #0\n");
#else
	"mov $0x114, %eax\nint $0x80\nud2\n");
#endif
static_assert(UNIX64_SYS_SIGNAL_RETURN == 0x114);

/* (cancelBits, number, four arguments): -ECANCELED if a cancellation is due,
 * otherwise the call. A SIGCANCEL from begin up to end arrives before the call
 * is made, or made again, and ends the thread; at end the call has had its
 * effect or returned EINTR. 21 is tcb_cancel_due()'s mask, 5 its value.
 */
extern "C" int64_t mowkow_cancel_syscall64(const int *bits, uint64_t number, uint64_t a,
	uint64_t b, uint64_t c, uint64_t d);
extern "C" const char mowkow_cancel_begin64[], mowkow_cancel_end64[];
__asm__ (".text\n.globl mowkow_cancel_syscall64, mowkow_cancel_begin64, mowkow_cancel_end64\n"
	"mowkow_cancel_syscall64:\n"
#ifdef __aarch64__
	"mov x9, x0\nmov x8, x1\nmov x0, x2\nmov x1, x3\nmov x2, x4\nmov x3, x5\n"
	"mov x4, #0\nmov x5, #0\n"
	"mowkow_cancel_begin64:\n"
	"ldr w10, [x9]\nmov w11, #21\nand w10, w10, w11\ncmp w10, #5\nb.eq 1f\nsvc #0\n"
	"mowkow_cancel_end64:\nret\n1:\nmov x0, #-125\nret\n");
#else
	"mov %rsi, %rax\nmov %rdi, %r11\nmov %rdx, %rdi\nmov %rcx, %rsi\nmov %r8, %rdx\n"
	"mov %r9, %r10\nxor %r8d, %r8d\nxor %r9d, %r9d\n"
	"mowkow_cancel_begin64:\n"
	"mov (%r11), %ecx\nand $21, %ecx\ncmp $5, %ecx\nje 1f\nint $0x80\n"
	"mowkow_cancel_end64:\nret\n1:\nmov $-125, %rax\nret\n");
#endif
static_assert(ECANCELED == 125 && mlibc::tcb_cancel_due(5) && !mlibc::tcb_cancel_due(21) &&
	(tcbCancelEnableBit | tcbCancelTriggerBit | tcbExitingBit) == 21);

extern "C" void __mlibc_do_cancel();

namespace {
/* A call that is a cancellation point. */
int64_t wait_call(uint64_t number, uint64_t a = 0, uint64_t b = 0, uint64_t c = 0,
	uint64_t d = 0)
{
	if (!mlibc::tcb_available_flag) { return call(number, a, b, c, d); }
	const int *bits = &mlibc::get_current_tcb()->cancelBits;
	int64_t result = mowkow_cancel_syscall64(bits, number, a, b, c, d);
	if (result == -ECANCELED || (result == -EINTR &&
		mlibc::tcb_cancel_due(__atomic_load_n(bits, __ATOMIC_RELAXED)))) { __mlibc_do_cancel(); }
	return result;
}

/* mlibc's handler, which wants to know the sender and where it interrupted. */
void (*cancel_action64)(int, siginfo_t *, void *);

void cancel_handler64(int number, uintptr_t interrupted)
{
	siginfo_t info = {};

	info.si_pid = mlibc::sys_getpid();
	info.si_code = SI_TKILL;
	cancel_action64(number, &info, &interrupted);
}
}

namespace mlibc {
void sys_libc_log(const char *message)
{
	size_t length = strlen(message);
	(void) call(UNIX64_SYS_WRITE, 2, (uintptr_t) message, length);
	(void) call(UNIX64_SYS_WRITE, 2, (uintptr_t) "\n", 1);
}

[[noreturn]] void sys_exit(int status)
{
	(void) call(UNIX64_SYS_EXIT, status);
	__builtin_trap();
}

[[noreturn]] void sys_libc_panic() { sys_exit(127); }

/* The kernel installs the native thread pointer for both startup and clone.
 * On AArch64 the last 16 bytes of the TCB precede the TLS block at TP + 16.
 */
static uintptr_t thread_pointer64(void *tcb)
{
#ifdef __aarch64__
	return (uintptr_t) tcb + (sizeof(Tcb) - TP_TCB_OFFSET);
#else
	return (uintptr_t) tcb;
#endif
}

int sys_tcb_set(void *pointer)
{
	return unix64_result_errno(call(UNIX64_SYS_TCB_SET, thread_pointer64(pointer)));
}

int sys_futex_tid() { return (int) call(UNIX64_SYS_THREAD_ID); }

template<int64_t (*invoke)(uint64_t, uint64_t, uint64_t, uint64_t, uint64_t)>
static int futex_wait64(int *pointer, int expected, const struct timespec *timeout)
{
	struct UNIX_TIMESPEC64 time;
	/* The kernel refuses centuries. Callers look at the clock after waking. */
	if (timeout) { time = {timeout->tv_sec < INT32_MAX ? timeout->tv_sec : INT32_MAX,
		timeout->tv_nsec}; }
	return unix64_result_errno(invoke(UNIX64_SYS_FUTEX_WAIT, (uintptr_t) pointer,
		(uint32_t) expected, timeout ? (uintptr_t) &time : 0, 0));
}

int sys_futex_wait(int *pointer, int expected, const struct timespec *timeout)
{
	return futex_wait64<call>(pointer, expected, timeout);
}

int sys_futex_wait_cancel(int *pointer, int expected, const struct timespec *timeout)
{
	return futex_wait64<wait_call>(pointer, expected, timeout);
}

int sys_futex_wake(int *pointer)
{
	return unix64_result_errno(call(UNIX64_SYS_FUTEX_WAKE, (uintptr_t) pointer));
}

static_assert(PROT_READ == UNIX64_PROT_READ && PROT_WRITE == UNIX64_PROT_WRITE &&
	PROT_EXEC == UNIX64_PROT_EXEC && MAP_SHARED == UNIX64_MAP_SHARED &&
	MAP_PRIVATE == UNIX64_MAP_PRIVATE && MAP_FIXED == UNIX64_MAP_FIXED &&
	MAP_ANONYMOUS == UNIX64_MAP_ANONYMOUS, "mmap ABI");

static struct UNIX_CREDENTIALS64 credentials64()
{
	struct UNIX_CREDENTIALS64 result;
	(void) call(UNIX64_SYS_CREDENTIALS, (uintptr_t) &result);
	return result;
}

static int set_ids64(int which, uint32_t real, uint32_t effective, uint32_t saved)
{
	return unix64_result_errno(call(UNIX64_SYS_SET_IDS, which, real, effective, saved));
}

/* The privileged change all three, others only the effective one. */
static int set_id64(int which, uint32_t id)
{
	uint32_t others = credentials64().uid[UNIX64_ID_EFFECTIVE] == 0 ? id : UINT32_MAX;
	return id == UINT32_MAX ? EINVAL : set_ids64(which, others, id, others);
}

static int set_pair64(int which, uint32_t real, uint32_t effective)
{
	auto now = credentials64();
	auto ids = which == UNIX64_IDS_USER ? now.uid : now.gid;
	uint32_t next = effective == UINT32_MAX ? ids[UNIX64_ID_EFFECTIVE] : effective;
	bool save = real != UINT32_MAX ||
		(effective != UINT32_MAX && effective != ids[UNIX64_ID_REAL]);
	return set_ids64(which, real, effective, save ? next : UINT32_MAX);
}

uid_t sys_getuid() { return credentials64().uid[UNIX64_ID_REAL]; }
uid_t sys_geteuid() { return credentials64().uid[UNIX64_ID_EFFECTIVE]; }
gid_t sys_getgid() { return credentials64().gid[UNIX64_ID_REAL]; }
gid_t sys_getegid() { return credentials64().gid[UNIX64_ID_EFFECTIVE]; }
int sys_setuid(uid_t id) { return set_id64(UNIX64_IDS_USER, id); }
int sys_setgid(gid_t id) { return set_id64(UNIX64_IDS_GROUP, id); }
int sys_seteuid(uid_t id) { return set_ids64(UNIX64_IDS_USER, UINT32_MAX, id, UINT32_MAX); }
int sys_setegid(gid_t id) { return set_ids64(UNIX64_IDS_GROUP, UINT32_MAX, id, UINT32_MAX); }
int sys_setreuid(uid_t real, uid_t effective)
{
	return set_pair64(UNIX64_IDS_USER, real, effective);
}
int sys_setregid(gid_t real, gid_t effective)
{
	return set_pair64(UNIX64_IDS_GROUP, real, effective);
}
int sys_setresuid(uid_t real, uid_t effective, uid_t saved)
{
	return set_ids64(UNIX64_IDS_USER, real, effective, saved);
}
int sys_setresgid(gid_t real, gid_t effective, gid_t saved)
{
	return set_ids64(UNIX64_IDS_GROUP, real, effective, saved);
}

int sys_getresuid(uid_t *real, uid_t *effective, uid_t *saved)
{
	auto now = credentials64();
	*real = now.uid[0]; *effective = now.uid[1]; *saved = now.uid[2];
	return 0;
}

int sys_getresgid(gid_t *real, gid_t *effective, gid_t *saved)
{
	auto now = credentials64();
	*real = now.gid[0]; *effective = now.gid[1]; *saved = now.gid[2];
	return 0;
}

int sys_getgroups(size_t size, gid_t *list, int *count)
{
	auto now = credentials64();
	if (size > INT32_MAX || (size && size < now.group_count)) { return EINVAL; }
	for (size_t i = 0; size && i < now.group_count; i++) { list[i] = now.groups[i]; }
	*count = (int) now.group_count;
	return 0;
}

static_assert(sizeof(gid_t) == 4 && NGROUPS_MAX == UNIX64_GROUPS_MAX);

int sys_setgroups(size_t size, const gid_t *list)
{
	return unix64_result_errno(call(UNIX64_SYS_SET_GROUPS, size, (uintptr_t) list));
}

int sys_vm_map(void *hint, size_t size, int protection, int flags, int fd, off_t offset,
	void **window)
{
	int64_t result = unix64_syscall6(UNIX64_SYS_MMAP, (uintptr_t) hint, size, protection, flags,
		fd, offset);
	int error = unix64_result_errno(result);
	if (!error) { *window = (void *) result; }
	return error;
}

static_assert(MS_ASYNC == UNIX64_MS_ASYNC && MS_INVALIDATE == UNIX64_MS_INVALIDATE &&
	MS_SYNC == UNIX64_MS_SYNC, "msync ABI");

int sys_msync(void *pointer, size_t size, int flags)
{
	return unix64_result_errno(call(UNIX64_SYS_MSYNC, (uintptr_t) pointer, size, flags));
}

int sys_vm_unmap(void *pointer, size_t size)
{
	return unix64_result_errno(call(UNIX64_SYS_MUNMAP, (uintptr_t) pointer, size));
}

int sys_anon_allocate(size_t size, void **pointer)
{
	return sys_vm_map(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS,
		-1, 0, pointer);
}

int sys_anon_free(void *pointer, size_t size) { return sys_vm_unmap(pointer, size); }

int sys_vm_protect(void *pointer, size_t size, int protection)
{
	return unix64_result_errno(call(UNIX64_SYS_MPROTECT, (uintptr_t) pointer, size, protection));
}

namespace {
/* The top of a new stack. */
struct START64 {
	void *entry;
	void *argument;
};

/* A forked child keeps its thread's ID in libc: locks taken before belong to
 * it. The kernel knows the thread by the child's PID.
 */
int forked_tid64, forked_kernel_tid64;

[[noreturn]] void thread_entry64(uintptr_t argument)
{
	auto start = (const START64 *) argument;
	auto self = get_current_tcb();

	/* The creator stores it and must be done with the TCB before this ends. */
	while (!__atomic_load_n(&self->tid, __ATOMIC_ACQUIRE)) { sys_futex_wait(&self->tid, 0, nullptr); }
	self->invokeThreadFunc(start->entry, start->argument);
	pthread_exit(self->returnValue.voidPtr);
}
}

/* A guard of at least a page always lies below; thread_free() counts on it. */
int sys_prepare_stack(void **stack, void *entry, void *argument, void *, size_t *size,
	size_t *guard, void **base)
{
	if (*stack) {
		*guard = 0;
		*base = *stack;
	} else {
		void *map;
		if (rounded_size(*size, size) || rounded_size(*guard ? *guard : 1, guard) ||
			*size > SIZE_MAX - *guard) { return EINVAL; }
		int error = sys_vm_map(nullptr, *guard + *size, PROT_READ | PROT_WRITE,
			MAP_PRIVATE | MAP_ANONYMOUS, -1, 0, &map);
		if (error) { return EAGAIN; }
		error = sys_vm_protect(map, *guard, PROT_NONE);
		if (error) { sys_vm_unmap(map, *guard + *size); return EAGAIN; }
		*base = (char *) map + *guard;
	}
	auto top = (START64 *) (((uintptr_t) *base + *size - sizeof(START64)) & ~(uintptr_t) 15);
	*top = {entry, argument};
	*stack = top;
	return 0;
}

int sys_clone(void *tcb, pid_t *tid, void *stack)
{
	int64_t result = call(UNIX64_SYS_THREAD_CREATE, (uintptr_t) thread_entry64,
		(uintptr_t) stack, thread_pointer64(tcb), (uintptr_t) stack);
	int error = unix64_result_errno(result);
	if (!error) { *tid = (pid_t) result; }
	return error;
}

[[noreturn]] void sys_thread_exit()
{
	(void) call(UNIX64_SYS_THREAD_EXIT, (uintptr_t) &get_current_tcb()->didExit);
	__builtin_trap();
}

int sys_tgkill(int pid, int tid, int number)
{
	if (pid != sys_getpid()) { return ESRCH; }
	return unix64_result_errno(call(UNIX64_SYS_THREAD_KILL,
		tid == forked_tid64 ? forked_kernel_tid64 : tid, number));
}

int sys_clock_get(int clock, time_t *seconds, long *nanoseconds)
{
	if (clock != CLOCK_MONOTONIC && clock != CLOCK_REALTIME) { return EINVAL; }
	struct UNIX_TIMESPEC64 time;
	int error = unix64_result_errno(call(UNIX64_SYS_CLOCK_GET, (uintptr_t) &time,
		clock == CLOCK_REALTIME ? UNIX64_CLOCK_REALTIME : UNIX64_CLOCK_MONOTONIC));
	if (!error) { *seconds = time.seconds; *nanoseconds = time.nanoseconds; }
	return error;
}

int sys_clock_getres(int clock, time_t *seconds, long *nanoseconds)
{
	if (clock != CLOCK_MONOTONIC && clock != CLOCK_REALTIME) { return EINVAL; }
	*seconds = 0; *nanoseconds = 10000000;
	return 0;
}

int sys_setitimer(int which, const struct itimerval *value, struct itimerval *old)
{
	struct UNIX_ITIMER64 input = {}, output;
	if (which != ITIMER_REAL) { return EINVAL; }
	if (value) {
		if (value->it_value.tv_usec < 0 || value->it_value.tv_usec >= 1000000 ||
			value->it_interval.tv_usec < 0 || value->it_interval.tv_usec >= 1000000) {
			return EINVAL;
		}
		input = {{value->it_interval.tv_sec, value->it_interval.tv_usec * 1000},
			{value->it_value.tv_sec, value->it_value.tv_usec * 1000}};
	}
	int error = unix64_result_errno(call(UNIX64_SYS_ITIMER,
		value ? (uintptr_t) &input : 0, (uintptr_t) &output));
	if (!error && old) {
		*old = {{output.interval.seconds, output.interval.nanoseconds / 1000},
			{output.value.seconds, output.value.nanoseconds / 1000}};
	}
	return error;
}

int sys_getitimer(int which, struct itimerval *value)
{
	return sys_setitimer(which, nullptr, value);
}

/* Milliseconds for the kernel, rounded up; -1, no limit, also for huge times. */
static int poll_time64(time_t seconds, long nanoseconds, int64_t *result)
{
	if (seconds < 0 || nanoseconds < 0 || nanoseconds >= 1000000000) { return EINVAL; }
	*result = seconds > INT64_MAX / 1000 - 1 ? -1 :
		(int64_t) seconds * 1000 + (nanoseconds + 999999) / 1000000;
	return 0;
}

int sys_sleep(time_t *seconds, long *nanoseconds)
{
	int64_t limit;
	struct UNIX_TIMESPEC64 start, now;
	int error = poll_time64(*seconds, *nanoseconds, &limit);
	if (error) { return error; }
	(void) call(UNIX64_SYS_CLOCK_GET, (uintptr_t) &start);
	error = unix64_result_errno(wait_call(UNIX64_SYS_POLL, 0, 0, limit));
	(void) call(UNIX64_SYS_CLOCK_GET, (uintptr_t) &now);
	/* What a handler left of it. */
	*seconds -= now.seconds - start.seconds;
	*nanoseconds -= now.nanoseconds - start.nanoseconds;
	if (*nanoseconds < 0) { *seconds -= 1; *nanoseconds += 1000000000; }
	if (*nanoseconds >= 1000000000) { *seconds += 1; *nanoseconds -= 1000000000; }
	if (!error || *seconds < 0) { *seconds = *nanoseconds = 0; }
	return error;
}

static_assert(sizeof(struct pollfd) == sizeof(struct UNIX_POLL64) &&
	POLLIN == UNIX64_POLLIN && POLLOUT == UNIX64_POLLOUT && POLLERR == UNIX64_POLLERR &&
	POLLHUP == UNIX64_POLLHUP && POLLNVAL == UNIX64_POLLNVAL, "poll ABI");

int sys_poll(struct pollfd *files, nfds_t count, int timeout, int *events)
{
	int64_t result = wait_call(UNIX64_SYS_POLL, (uintptr_t) files, count, (int64_t) timeout);
	int error = unix64_result_errno(result);
	if (!error) { *events = (int) result; }
	return error;
}

int sys_pselect(int count, fd_set *read_set, fd_set *write_set, fd_set *except_set,
	const struct timespec *timeout, const sigset_t *mask, int *events)
{
	fd_set *sets[] = {read_set, write_set, except_set};
	const short bits[] = {POLLIN | POLLHUP | POLLERR, POLLOUT | POLLERR, POLLPRI};
	struct pollfd files[32];
	uint64_t wire = 0;
	int64_t limit = -1;
	nfds_t used = 0;

	if (count < 0 || count > FD_SETSIZE) { return EINVAL; }
	if (timeout) {
		int error = poll_time64(timeout->tv_sec, timeout->tv_nsec, &limit);
		if (error) { return error; }
	}
	for (int fd = 0; fd < count; fd++) {
		short wanted = 0;
		for (int i = 0; i < 3; i++) {
			if (sets[i] && FD_ISSET(fd, sets[i])) { wanted |= bits[i]; }
		}
		if (!wanted) { continue; }
		if (used == 32) { return EBADF; }
		files[used++] = {.fd = fd, .events = wanted, .revents = 0};
	}
	if (mask) { wire = signal_set64(mask); }
	int error = unix64_result_errno(wait_call(UNIX64_SYS_POLL, (uintptr_t) files, used, limit,
		mask ? (uintptr_t) &wire : 0));
	if (error) { return error; }
	for (nfds_t i = 0; i < used; i++) {
		if (files[i].revents & POLLNVAL) { return EBADF; }
	}
	*events = 0;
	for (nfds_t i = 0; i < used; i++) {
		for (int j = 0; j < 3; j++) {
			if (!sets[j] || !FD_ISSET(files[i].fd, sets[j])) { continue; }
			if (files[i].revents & bits[j]) { ++*events; }
			else { FD_CLR(files[i].fd, sets[j]); }
		}
	}
	return 0;
}

/* `context` is what cancel_handler64() passed on. */
int sys_before_cancellable_syscall(ucontext_t *context)
{
	uintptr_t interrupted = *(uintptr_t *) context;

	return interrupted >= (uintptr_t) mowkow_cancel_begin64 &&
		interrupted < (uintptr_t) mowkow_cancel_end64 &&
		tcb_cancel_due(__atomic_load_n(&get_current_tcb()->cancelBits, __ATOMIC_RELAXED));
}

int sys_sigaction(int number, const struct sigaction *action, struct sigaction *old)
{
	struct UNIX_SIGACTION64 wire = {}, previous;

	/* Only mlibc's PthreadSignalInstaller, before main. */
	if (number == SIGCANCEL) {
		if (!action || cancel_action64) { return EINVAL; }
		cancel_action64 = action->sa_sigaction;
		return unix64_result_errno(call(UNIX64_SYS_SIGNAL_SET, (uintptr_t) cancel_handler64,
			(uintptr_t) mowkow_signal_restorer64));
	}
	if (action) {
		/* NOTE: no siginfo or alternate stack until B1. */
		if (action->sa_flags & ~SA_ALL64) { return ENOTSUP; }
		wire.handler = (uintptr_t) action->sa_handler;
		wire.restorer = (uintptr_t) mowkow_signal_restorer64;
		wire.mask = signal_set64(&action->sa_mask);
		wire.flags = (uint32_t) action->sa_flags;
	}
	int error = unix64_result_errno(call(UNIX64_SYS_SIGACTION, number,
		action ? (uintptr_t) &wire : 0, old ? (uintptr_t) &previous : 0));
	if (!error && old) {
		memset(old, 0, sizeof(*old));
		old->sa_handler = (void (*)(int)) (uintptr_t) previous.handler;
		old->sa_flags = previous.flags;
		signal_unpack64(&old->sa_mask, previous.mask);
	}
	return error;
}

int sys_sigprocmask(int how, const sigset_t *set, sigset_t *old)
{
	/* Blocking nothing only reads. */
	int64_t result = call(UNIX64_SYS_SIGMASK, set ? how : SIG_BLOCK,
		set ? signal_set64(set) : 0);
	int error = unix64_result_errno(result);
	if (!error && old) { signal_unpack64(old, (uint32_t) result); }
	return error;
}

int sys_thread_sigmask(int how, const sigset_t *set, sigset_t *old)
{
	return sys_sigprocmask(how, set, old);
}

int sys_sigpending(sigset_t *set)
{
	signal_unpack64(set, (uint32_t) call(UNIX64_SYS_SIGPENDING));
	return 0;
}

int sys_sigsuspend(const sigset_t *set)
{
	return unix64_result_errno(wait_call(UNIX64_SYS_SIGSUSPEND, signal_set64(set)));
}

int sys_pause()
{
	return unix64_result_errno(wait_call(UNIX64_SYS_SIGSUSPEND,
		call(UNIX64_SYS_SIGMASK, SIG_BLOCK, 0)));
}

int sys_kill(int pid, int number)
{
	return unix64_result_errno(call(UNIX64_SYS_KILL, (int64_t) pid, (int64_t) number));
}

int sys_setpgid(pid_t pid, pid_t pgid)
{
	return unix64_result_errno(call(UNIX64_SYS_SETPGID, (int64_t) pid, (int64_t) pgid));
}

static int identity64(int64_t result, pid_t *output)
{
	int error = unix64_result_errno(result);
	if (!error) { *output = (pid_t) result; }
	return error;
}

int sys_getpgid(pid_t pid, pid_t *pgid)
{
	return identity64(call(UNIX64_SYS_GETPGID, (int64_t) pid), pgid);
}

int sys_getsid(pid_t pid, pid_t *sid)
{
	return identity64(call(UNIX64_SYS_GETSID, (int64_t) pid), sid);
}

int sys_setsid(pid_t *sid) { return identity64(call(UNIX64_SYS_SETSID), sid); }

/* FAT has no permission bits, so mode is ignored. Other flags are unsupported
 * until the VFS; O_RDONLY with O_CREAT/O_TRUNC and O_EXCL without O_CREAT are
 * EINVAL.
 */
int sys_open(const char *path, int flags, mode_t mode, int *fd)
{
	/* Opening never takes a terminal, and there are no symbolic links. */
	flags &= ~(O_NOCTTY | O_NOFOLLOW);
	if (flags & ~(O_CLOEXEC | O_ACCMODE | O_CREAT | O_EXCL | O_TRUNC | O_APPEND |
		O_DIRECTORY)) {
		return ENOTSUP;
	}
	int access = flags & O_ACCMODE;
	if (access != O_RDONLY && access != O_WRONLY && access != O_RDWR) { return EINVAL; }
	uint64_t wire = (access == O_WRONLY ? UNIX64_OPEN_WRONLY : 0) |
		(access == O_RDWR ? UNIX64_OPEN_RDWR : 0) |
		((flags & O_CLOEXEC) ? UNIX64_OPEN_CLOEXEC : 0) |
		((flags & O_DIRECTORY) ? UNIX64_OPEN_DIRECTORY : 0) |
		((flags & O_CREAT) ? UNIX64_OPEN_CREAT | UNIX64_OPEN_MODE : 0) |
		((flags & O_TRUNC) ? UNIX64_OPEN_TRUNC : 0) |
		((flags & O_APPEND) ? UNIX64_OPEN_APPEND : 0) |
		((flags & O_EXCL) ? UNIX64_OPEN_EXCL : 0);
	int64_t result = wait_call(UNIX64_SYS_OPEN, (uintptr_t) path, wire, mode);
	int error = unix64_result_errno(result);
	if (!error) { *fd = (int) result; }
	return error;
}

int sys_open_dir(const char *path, int *handle)
{
	int64_t result = call(UNIX64_SYS_OPEN, (uintptr_t) path,
		UNIX64_OPEN_CLOEXEC | UNIX64_OPEN_DIRECTORY);
	int error = unix64_result_errno(result);

	if (!error) { *handle = (int) result; }
	return error;
}

int sys_read_entries(int handle, void *buffer, size_t max_size, size_t *bytes_read)
{
	UNIX_DIRENT64 wire;
	struct dirent entry = {};

	if (max_size < sizeof(entry)) { return EINVAL; }
	int64_t result = call(UNIX64_SYS_READDIR, handle, (uintptr_t) &wire);
	if (result < 0) { return unix64_result_errno(result); }
	if (result == 0) {
		*bytes_read = 0;
		return 0;
	}
	static_assert(sizeof(entry.d_name) >= sizeof(wire.name));
	entry.d_ino = wire.inode;
	entry.d_off = wire.next;
	entry.d_type = IFTODT(wire.type);
	entry.d_reclen = sizeof(entry);
	memcpy(entry.d_name, wire.name, sizeof(wire.name));
	memcpy(buffer, &entry, sizeof(entry));
	*bytes_read = sizeof(entry);
	return 0;
}

/* dup3 flags are unsupported; the Linux option that passes them is disabled. */
int sys_dup(int fd, int flags, int *newfd)
{
	if (flags & ~O_CLOEXEC) { return EINVAL; }
	int64_t result = call(UNIX64_SYS_FCNTL, fd,
		(flags & O_CLOEXEC) ? UNIX64_F_DUPFD_CLOEXEC : UNIX64_F_DUPFD, 0);
	int error = unix64_result_errno(result);
	if (!error) { *newfd = (int) result; }
	return error;
}

int sys_pipe(int *fds, int flags)
{
	int32_t wire[2];

	if (flags & ~(O_CLOEXEC | O_NONBLOCK)) { return EINVAL; }
	int error = unix64_result_errno(call(UNIX64_SYS_PIPE, (uintptr_t) wire,
		((flags & O_CLOEXEC) ? UNIX64_PIPE_CLOEXEC : 0) |
		((flags & O_NONBLOCK) ? UNIX64_PIPE_NONBLOCK : 0)));
	if (!error) { fds[0] = wire[0]; fds[1] = wire[1]; }
	return error;
}

int sys_dup2(int fd, int flags, int newfd)
{
	if (flags) { return EINVAL; }
	return unix64_result_errno(call(UNIX64_SYS_DUP2, fd, newfd));
}

/* Translate libc F_* and FD_CLOEXEC explicitly; the wire is not a libc ABI. */
int sys_fcntl(int fd, int request, va_list args, int *result)
{
	uint64_t command;
	uint64_t argument = 0;

	switch (request) {
	case F_DUPFD:
	case F_DUPFD_CLOEXEC: {
		int minimum = va_arg(args, int);
		if (minimum < 0) { return EINVAL; }
		command = request == F_DUPFD ? UNIX64_F_DUPFD : UNIX64_F_DUPFD_CLOEXEC;
		argument = (uint64_t) minimum;
		break;
	}
	case F_GETFD: command = UNIX64_F_GETFD; break;
	case F_GETFL: command = UNIX64_F_GETFL; break;
	case F_SETFL: {
		int flags = va_arg(args, int);
		if (flags & ~(O_ACCMODE | O_APPEND | O_NONBLOCK)) { return EINVAL; }
		command = UNIX64_F_SETFL;
		argument = ((flags & O_APPEND) ? UNIX64_FL_APPEND : 0) |
			((flags & O_NONBLOCK) ? UNIX64_FL_NONBLOCK : 0);
		break;
	}
	case F_SETFD: {
		int flags = va_arg(args, int);
		if (flags & ~FD_CLOEXEC) { return EINVAL; }
		command = UNIX64_F_SETFD;
		argument = (flags & FD_CLOEXEC) ? UNIX64_FD_CLOEXEC : 0;
		break;
	}
	default: return EINVAL;
	}
	int64_t value = call(UNIX64_SYS_FCNTL, fd, command, argument);
	int error = unix64_result_errno(value);
	if (error) { return error; }
	if (request == F_GETFD) {
		*result = (value & UNIX64_FD_CLOEXEC) ? FD_CLOEXEC : 0;
	} else if (request == F_GETFL) {
		uint64_t access = value & UNIX64_FL_ACCMODE;
		*result = (access == UNIX64_FL_WRONLY ? O_WRONLY :
			access == UNIX64_FL_RDWR ? O_RDWR : O_RDONLY) |
			((value & UNIX64_FL_APPEND) ? O_APPEND : 0) |
			((value & UNIX64_FL_NONBLOCK) ? O_NONBLOCK : 0);
	} else {
		*result = (int) value;
	}
	return 0;
}

/* No dirfd until the VFS: fds, plain paths and AT_FDCWD only. No symlinks
 * exist, so AT_SYMLINK_NOFOLLOW changes nothing. Translate field by field.
 */
int sys_stat(fsfd_target target, int fd, const char *path, int flags, struct stat *out)
{
	if (flags & ~(AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH)) { return EINVAL; }
	struct UNIX_STAT64 wire = {};
	int64_t result;
	if (target == fsfd_target::fd ||
		(target == fsfd_target::fd_path && (flags & AT_EMPTY_PATH) && !*path)) {
		result = call(UNIX64_SYS_FSTAT, fd, (uintptr_t) &wire);
	} else if (target == fsfd_target::path ||
		(target == fsfd_target::fd_path && fd == AT_FDCWD)) {
		result = call(UNIX64_SYS_STAT, (uintptr_t) path, (uintptr_t) &wire);
	} else {
		return ENOTSUP;
	}
	int error = unix64_result_errno(result);
	if (error) { return error; }
	uint32_t type = wire.mode & UNIX64_S_IFMT;
	*out = {};
	out->st_dev = wire.device;
	out->st_ino = wire.inode;
	out->st_nlink = wire.links;
	out->st_mode = (type == UNIX64_S_IFDIR ? S_IFDIR : type == UNIX64_S_IFCHR ? S_IFCHR :
		type == UNIX64_S_IFIFO ? S_IFIFO :
		type == UNIX64_S_IFREG ? S_IFREG : 0) | (wire.mode & 07777);
	out->st_uid = wire.uid;
	out->st_gid = wire.gid;
	out->st_rdev = wire.special_device;
	out->st_size = wire.size;
	out->st_blksize = wire.block_size;
	out->st_blocks = wire.blocks;
	out->st_atim = {wire.access_time.seconds, wire.access_time.nanoseconds};
	out->st_mtim = {wire.modify_time.seconds, wire.modify_time.nanoseconds};
	out->st_ctim = {wire.change_time.seconds, wire.change_time.nanoseconds};
	return 0;
}

int sys_close(int fd) { return unix64_result_errno(wait_call(UNIX64_SYS_CLOSE, fd)); }
int sys_isatty(int fd) { return unix64_result_errno(call(UNIX64_SYS_ISATTY, fd)); }

int sys_ptsname(int fd, char *buffer, size_t size)
{
	int64_t number = call(UNIX64_SYS_TTY_CONTROL, fd, UNIX64_TTY_NUMBER);
	char name[] = "/dev/pts/00";
	size_t length = sizeof(name) - 1;

	if (number < 0) { return unix64_result_errno(number); }
	name[length - 1] = static_cast<char>('0' + number % 10);
	name[length - 2] = static_cast<char>('0' + number / 10);
	if (number < 10) {
		name[length - 2] = name[length - 1];
		name[--length] = '\0';
	}
	if (size <= length) { return ERANGE; }
	memcpy(buffer, name, length + 1);
	return 0;
}

/* A pseudoterminal is usable from the start. */
int sys_unlockpt(int fd)
{
	return call(UNIX64_SYS_TTY_CONTROL, fd, UNIX64_TTY_NUMBER) < 0 ? EINVAL : 0;
}

/* A console window has no other name; it is always its session's terminal. */
int sys_ttyname(int fd, char *buffer, size_t size)
{
	static const char name[] = "/dev/tty";

	if (int error = sys_isatty(fd); error != 0) { return error; }
	if (int error = sys_ptsname(fd, buffer, size); error != ENOTTY) { return error; }
	if (size < sizeof(name)) { return ERANGE; }
	memcpy(buffer, name, sizeof(name));
	return 0;
}

int sys_tcgetattr(int fd, struct termios *attributes)
{
	UNIX_TERMIOS64 wire;
	int error = tty_control64(fd, UNIX64_TTY_GETATTR, &wire);

	if (error != 0) { return error; }
	memset(attributes, 0, sizeof(*attributes));
	attributes->c_iflag = wire.iflag;
	attributes->c_oflag = wire.oflag;
	attributes->c_cflag = wire.cflag;
	attributes->c_lflag = wire.lflag;
	memcpy(attributes->c_cc, wire.cc, sizeof(wire.cc));
	attributes->ibaud = attributes->obaud = wire.cflag & CBAUD;
	return 0;
}

int sys_tcsetattr(int fd, int when, const struct termios *attributes)
{
	UNIX_TERMIOS64 wire = {attributes->c_iflag, attributes->c_oflag, attributes->c_cflag,
		attributes->c_lflag, {}};

	memcpy(wire.cc, attributes->c_cc, sizeof(wire.cc));
	return unix64_result_errno(call(UNIX64_SYS_TTY_CONTROL, fd, UNIX64_TTY_SETATTR,
		reinterpret_cast<uintptr_t>(&wire), static_cast<uintptr_t>(when)));
}

int sys_tcflush(int fd, int queue) { return tty_control64(fd, UNIX64_TTY_FLUSH, queue); }
int sys_tcflow(int fd, int action) { return tty_control64(fd, UNIX64_TTY_FLOW, action); }
int sys_tcdrain(int fd)
{
	return unix64_result_errno(wait_call(UNIX64_SYS_TTY_CONTROL, fd, UNIX64_TTY_DRAIN));
}

int sys_ioctl(int fd, unsigned long request, void *argument, int *result)
{
	*result = 0;
	switch (request) {
	case TIOCGPGRP:
	case TIOCGSID: {
		intptr_t value = call(UNIX64_SYS_TTY_CONTROL, fd, request == TIOCGSID ?
			UNIX64_TTY_GETSID : UNIX64_TTY_GETPGRP);

		if (value < 0) { return unix64_result_errno(value); }
		*static_cast<pid_t *>(argument) = static_cast<pid_t>(value);
		return 0;
	}
	case TIOCSPGRP:
		return tty_control64(fd, UNIX64_TTY_SETPGRP, *static_cast<const pid_t *>(argument));
	case TIOCGWINSZ: return tty_control64(fd, UNIX64_TTY_GETSIZE, argument);
	case TIOCSCTTY: return tty_control64(fd, UNIX64_TTY_CONTROL_SET, 0);
	case TIOCNOTTY: return tty_control64(fd, UNIX64_TTY_CONTROL_LEAVE, 0);
	case TIOCSWINSZ: return tty_control64(fd, UNIX64_TTY_SETSIZE, argument);
	default: return EINVAL;
	}
}

int sys_read(int fd, void *buffer, size_t size, ssize_t *count)
{
	int64_t result = wait_call(UNIX64_SYS_READ, fd, (uintptr_t) buffer, size);
	int error = unix64_result_errno(result);
	if (!error) { *count = result; }
	return error;
}

int sys_write(int fd, const void *buffer, size_t size, ssize_t *count)
{
	int64_t result = wait_call(UNIX64_SYS_WRITE, fd, (uintptr_t) buffer, size);
	int error = unix64_result_errno(result);
	if (!error) { *count = result; }
	return error;
}

/* Without address for a datagram or accept; family 0 is AF_UNSPEC. */
static int address_in64(UNIX_ADDRESS64 *wire, const struct sockaddr *address, socklen_t size)
{
	*wire = {};
	if (address == nullptr) { return EFAULT; }
	if (size < sizeof(address->sa_family)) { return EINVAL; }
	switch (address->sa_family) {
	case AF_UNSPEC: return 0;
	case AF_INET: {
		struct sockaddr_in inet;

		if (size < sizeof(inet)) { return EINVAL; }
		memcpy(&inet, address, sizeof(inet));
		wire->family = UNIX64_AF_INET;
		wire->port = inet.sin_port;
		wire->address = inet.sin_addr.s_addr;
		return 0;
	}
	case AF_UNIX: {
		size_t length = size - offsetof(struct sockaddr_un, sun_path);
		const char *path = reinterpret_cast<const struct sockaddr_un *>(address)->sun_path;

		if (size <= offsetof(struct sockaddr_un, sun_path)) { return EINVAL; }
		length = strnlen(path, length);
		/* Neither names without a file, nor one without room for the NUL. */
		if (length == 0) { return EINVAL; }
		if (length >= sizeof(wire->path)) { return ENAMETOOLONG; }
		wire->family = UNIX64_AF_LOCAL;
		memcpy(wire->path, path, length);
		return 0;
	}
	default: return EAFNOSUPPORT;
	}
}

/* Cut to `size` bytes; the result is the whole length. */
static socklen_t address_out64(const UNIX_ADDRESS64 *wire, struct sockaddr *address,
	socklen_t size)
{
	union {
		struct sockaddr_in inet;
		struct sockaddr_un local;
	} out = {};
	socklen_t length;

	if (wire->family == UNIX64_AF_INET) {
		out.inet.sin_family = AF_INET;
		out.inet.sin_port = wire->port;
		out.inet.sin_addr.s_addr = wire->address;
		length = sizeof(out.inet);
	} else if (wire->family == UNIX64_AF_LOCAL) {
		out.local.sun_family = AF_UNIX;
		length = (socklen_t) strnlen(wire->path, sizeof(wire->path));
		memcpy(out.local.sun_path, wire->path, length);
		length += offsetof(struct sockaddr_un, sun_path) + (length != 0);
	} else {
		return 0;
	}
	if (address != nullptr) { memcpy(address, &out, length < size ? length : size); }
	return length;
}

static uint64_t socket_type64(int type)
{
	uint64_t wire = type & ~(SOCK_CLOEXEC | SOCK_NONBLOCK);

	/* What is not a type here must not look like a flag there. */
	if (wire > 0xff) { return 0xff; }
	return wire | (type & SOCK_CLOEXEC ? UNIX64_SOCK_CLOEXEC : 0) |
		(type & SOCK_NONBLOCK ? UNIX64_SOCK_NONBLOCK : 0);
}

/* Families and types have the kernel's numbers. */
static_assert(AF_UNIX == UNIX64_AF_LOCAL && AF_INET == UNIX64_AF_INET &&
	SOCK_STREAM == UNIX64_SOCK_STREAM && SOCK_DGRAM == UNIX64_SOCK_DATAGRAM &&
	SHUT_RD == UNIX64_SHUT_READ && SHUT_WR == UNIX64_SHUT_WRITE &&
	SHUT_RDWR == UNIX64_SHUT_BOTH);

int sys_socket(int family, int type, int protocol, int *fd)
{
	int64_t result = call(UNIX64_SYS_SOCKET, family, socket_type64(type), protocol);
	int error = unix64_result_errno(result);

	if (!error) { *fd = (int) result; }
	return error;
}

int sys_socketpair(int family, int type, int protocol, int *fds)
{
	return unix64_result_errno(call(UNIX64_SYS_SOCKETPAIR, family, socket_type64(type),
		protocol, (uintptr_t) fds));
}

int sys_bind(int fd, const struct sockaddr *address, socklen_t size)
{
	UNIX_ADDRESS64 wire;
	int error = address_in64(&wire, address, size);

	return error ? error : unix64_result_errno(call(UNIX64_SYS_BIND, fd, (uintptr_t) &wire));
}

int sys_connect(int fd, const struct sockaddr *address, socklen_t size)
{
	UNIX_ADDRESS64 wire;
	int error = address_in64(&wire, address, size);

	return error ? error :
		unix64_result_errno(wait_call(UNIX64_SYS_CONNECT, fd, (uintptr_t) &wire));
}

int sys_listen(int fd, int backlog)
{
	return unix64_result_errno(call(UNIX64_SYS_LISTEN, fd, backlog));
}

int sys_accept(int fd, int *newfd, struct sockaddr *address, socklen_t *size, int flags)
{
	UNIX_ADDRESS64 wire;

	if (flags & ~(SOCK_CLOEXEC | SOCK_NONBLOCK)) { return EINVAL; }
	if (address != nullptr && size == nullptr) { return EFAULT; }
	int64_t result = wait_call(UNIX64_SYS_ACCEPT, fd, (uintptr_t) &wire, socket_type64(flags));
	int error = unix64_result_errno(result);

	if (error) { return error; }
	if (address != nullptr) { *size = address_out64(&wire, address, *size); }
	*newfd = (int) result;
	return 0;
}

static int socket_name64(int fd, struct sockaddr *address, socklen_t size, socklen_t *actual,
	int peer)
{
	UNIX_ADDRESS64 wire;
	int error = unix64_result_errno(call(UNIX64_SYS_SOCKET_NAME, fd, (uintptr_t) &wire, peer));

	if (!error) { *actual = address_out64(&wire, address, size); }
	return error;
}

int sys_sockname(int fd, struct sockaddr *address, socklen_t size, socklen_t *actual)
{
	return socket_name64(fd, address, size, actual, 0);
}

int sys_peername(int fd, struct sockaddr *address, socklen_t size, socklen_t *actual)
{
	return socket_name64(fd, address, size, actual, 1);
}

int sys_shutdown(int fd, int how)
{
	return unix64_result_errno(call(UNIX64_SYS_SHUTDOWN, fd, how));
}

static int64_t socket_option64(int fd, int option, int64_t *value, int writing)
{
	return call(UNIX64_SYS_SOCKET_OPTION, fd, option, (uintptr_t) value, writing);
}

static int message_flags64(int flags, uint64_t *wire)
{
	*wire = (flags & MSG_PEEK ? UNIX64_MSG_PEEK : 0) |
		(flags & MSG_DONTWAIT ? UNIX64_MSG_DONTWAIT : 0) |
		(flags & MSG_WAITALL ? UNIX64_MSG_WAITALL : 0) |
		(flags & MSG_NOSIGNAL ? UNIX64_MSG_NOSIGNAL : 0);
	/* MORE only asks for fewer packets; no descriptors ever arrive to be closed. */
	return flags & ~(MSG_PEEK | MSG_DONTWAIT | MSG_WAITALL | MSG_NOSIGNAL | MSG_MORE |
		MSG_CMSG_CLOEXEC) ? EOPNOTSUPP : 0;
}

ssize_t sys_sendto(int fd, const void *buffer, size_t size, int flags,
	const struct sockaddr *address, socklen_t address_size, ssize_t *count)
{
	UNIX_MESSAGE64 message = {};
	uint64_t wire;
	int error = message_flags64(flags, &wire);

	if (!error && address != nullptr) {
		error = address_in64(&message.address, address, address_size);
	}
	if (error) { return error; }
	message.buffer = (uintptr_t) buffer;
	message.size = size;
	int64_t result = wait_call(UNIX64_SYS_SEND, fd, (uintptr_t) &message, wire);
	error = unix64_result_errno(result);
	if (!error) { *count = result; }
	return error;
}

static int receive64(int fd, void *buffer, size_t size, int flags, struct sockaddr *address,
	socklen_t *address_size, ssize_t *count, int *result_flags)
{
	UNIX_MESSAGE64 message = {};
	uint64_t wire;
	int error = message_flags64(flags, &wire);

	if (error) { return error; }
	if (address != nullptr && address_size == nullptr) { return EFAULT; }
	message.buffer = (uintptr_t) buffer;
	message.size = size;
	int64_t result = wait_call(UNIX64_SYS_RECEIVE, fd, (uintptr_t) &message, wire);
	error = unix64_result_errno(result);
	if (error) { return error; }
	if (address_size != nullptr) {
		*address_size = address_out64(&message.address, address, *address_size);
	}
	*result_flags = message.flags & UNIX64_MSG_TRUNCATED ? MSG_TRUNC : 0;
	*count = result;
	return 0;
}

ssize_t sys_recvfrom(int fd, void *buffer, size_t size, int flags, struct sockaddr *address,
	socklen_t *address_size, ssize_t *count)
{
	int ignored;

	return receive64(fd, buffer, size, flags, address, address_size, count, &ignored);
}

/* The largest UDP datagram. */
static constexpr size_t gather_size64 = 65507;

/* In one piece: what a datagram must be, and simplest for a stream too. */
int sys_msg_send(int fd, const struct msghdr *header, int flags, ssize_t *count)
{
	const struct sockaddr *address = static_cast<const struct sockaddr *>(header->msg_name);
	size_t total = 0, done = 0;

	if (header->msg_controllen != 0) { return EOPNOTSUPP; }
	if (header->msg_iovlen == 1) {
		return sys_sendto(fd, header->msg_iov->iov_base, header->msg_iov->iov_len, flags,
			address, header->msg_namelen, count);
	}
	for (size_t i = 0; i < header->msg_iovlen; i++) {
		if (__builtin_add_overflow(total, header->msg_iov[i].iov_len, &total)) { return EINVAL; }
	}
	int64_t type = 0;
	int error = unix64_result_errno(socket_option64(fd, UNIX64_SO_TYPE, &type, 0));
	if (error) { return error; }
	/* A stream may take less than asked. */
	if (total > gather_size64) {
		if (type == UNIX64_SOCK_DATAGRAM) { return EMSGSIZE; }
		total = gather_size64;
	}
	char buffer[total + 1];
	for (size_t i = 0; done < total; i++) {
		size_t part = header->msg_iov[i].iov_len;

		if (part > total - done) { part = total - done; }
		memcpy(buffer + done, header->msg_iov[i].iov_base, part);
		done += part;
	}
	return sys_sendto(fd, buffer, total, flags, address, header->msg_namelen, count);
}

int sys_msg_recv(int fd, struct msghdr *header, int flags, ssize_t *count)
{
	struct sockaddr *address = static_cast<struct sockaddr *>(header->msg_name);
	size_t total = 0, done = 0;

	for (size_t i = 0; i < header->msg_iovlen; i++) {
		if (__builtin_add_overflow(total, header->msg_iov[i].iov_len, &total)) { return EINVAL; }
	}
	if (total > gather_size64) { total = gather_size64; }
	char buffer[header->msg_iovlen == 1 ? 1 : total + 1];
	void *target = buffer;
	if (header->msg_iovlen == 1) {
		target = header->msg_iov->iov_base;
		total = header->msg_iov->iov_len;
	}
	int error = receive64(fd, target, total, flags, address,
		address != nullptr ? &header->msg_namelen : nullptr, count, &header->msg_flags);
	if (error) { return error; }
	header->msg_controllen = 0;
	for (size_t i = 0; target == buffer && done < (size_t) *count; i++) {
		size_t part = header->msg_iov[i].iov_len;

		if (part > (size_t) *count - done) { part = (size_t) *count - done; }
		memcpy(header->msg_iov[i].iov_base, buffer + done, part);
		done += part;
	}
	return 0;
}

static int option_number64(int layer, int number)
{
	if (layer == IPPROTO_TCP) { return number == TCP_NODELAY ? UNIX64_SO_NO_DELAY : 0; }
	if (layer != SOL_SOCKET) { return 0; }
	switch (number) {
	case SO_ERROR: return UNIX64_SO_ERROR;
	case SO_TYPE: return UNIX64_SO_TYPE;
	case SO_DOMAIN: return UNIX64_SO_DOMAIN;
	case SO_ACCEPTCONN: return UNIX64_SO_LISTENING;
	case SO_RCVTIMEO: return UNIX64_SO_RECEIVE_TIMEOUT;
	case SO_SNDTIMEO: return UNIX64_SO_SEND_TIMEOUT;
	case SO_REUSEADDR: return UNIX64_SO_REUSE_ADDRESS;
	case SO_KEEPALIVE: return UNIX64_SO_KEEP_ALIVE;
	case SO_BROADCAST: return UNIX64_SO_BROADCAST;
	case SO_RCVBUF: return UNIX64_SO_RECEIVE_BUFFER;
	case SO_SNDBUF: return UNIX64_SO_SEND_BUFFER;
	default: return 0;
	}
}

static bool option_time64(int option)
{
	return option == UNIX64_SO_RECEIVE_TIMEOUT || option == UNIX64_SO_SEND_TIMEOUT;
}

int sys_getsockopt(int fd, int layer, int number, void *__restrict buffer,
	socklen_t *__restrict size)
{
	const int option = option_number64(layer, number);
	int64_t value = 0;
	/* Without an option of ours it still tells what `fd` is. */
	int error = unix64_result_errno(socket_option64(fd, option, &value, 0));
	struct timeval time = {(time_t) (value / 1000), (suseconds_t) (value % 1000 * 1000)};
	int number_value = (int) value;

	if (error) { return error; }
	const void *from = option_time64(option) ? static_cast<const void *>(&time) : &number_value;
	socklen_t length = option_time64(option) ? sizeof(time) : sizeof(number_value);
	if (*size > length) { *size = length; }
	memcpy(buffer, from, *size);
	return 0;
}

int sys_setsockopt(int fd, int layer, int number, const void *buffer, socklen_t size)
{
	const int option = option_number64(layer, number);
	int64_t value;

	if (option_time64(option)) {
		struct timeval time;

		if (size < sizeof(time)) { return EINVAL; }
		memcpy(&time, buffer, sizeof(time));
		if (time.tv_usec < 0 || time.tv_usec >= 1000000) { return EDOM; }
		if (time.tv_sec < 0 || time.tv_sec > INT64_MAX / 1000 - 1) { return EDOM; }
		value = time.tv_sec * 1000 + (time.tv_usec + 999) / 1000;
	} else {
		int number_value;

		if (size < sizeof(number_value)) { return EINVAL; }
		memcpy(&number_value, buffer, sizeof(number_value));
		value = number_value;
	}
	return unix64_result_errno(socket_option64(fd, option, &value, 1));
}

/* For AI_ADDRCONFIG. */
int sys_inet_configured(bool *ipv4, bool *ipv6)
{
	*ipv4 = true;
	*ipv6 = false;
	return 0;
}

int sys_pread(int fd, void *buffer, size_t size, off_t offset, ssize_t *count)
{
	int64_t result = wait_call(UNIX64_SYS_PREAD, fd, (uintptr_t) buffer, size, offset);
	int error = unix64_result_errno(result);
	if (!error) { *count = result; }
	return error;
}

int sys_pwrite(int fd, const void *buffer, size_t size, off_t offset, ssize_t *count)
{
	int64_t result = wait_call(UNIX64_SYS_PWRITE, fd, (uintptr_t) buffer, size, offset);
	int error = unix64_result_errno(result);
	if (!error) { *count = result; }
	return error;
}

int sys_seek(int fd, off_t offset, int whence, off_t *position)
{
	int64_t result = call(UNIX64_SYS_SEEK, fd, offset, whence);
	int error = unix64_result_errno(result);
	if (!error) { *position = result; }
	return error;
}

/* size_t carries off_t bits; the kernel rejects a negative length (EINVAL). */
int sys_ftruncate(int fd, size_t size)
{
	return unix64_result_errno(call(UNIX64_SYS_FTRUNCATE, fd, size));
}

int sys_chdir(const char *path)
{
	return unix64_result_errno(call(UNIX64_SYS_CHDIR, (uintptr_t) path));
}

/* The kernel still needs a canonical path to change directory. */
int sys_fchdir(int fd)
{
	UNIX_STAT64 wire = {};
	int error = unix64_result_errno(call(UNIX64_SYS_FSTAT, fd, (uintptr_t) &wire));
	return error ? error : S_ISDIR(wire.mode) ? ENOTSUP : ENOTDIR;
}

/* The kernel returns the length; libc only wants success. */
int sys_getcwd(char *buffer, size_t size)
{
	return unix64_result_errno(call(UNIX64_SYS_GETCWD, (uintptr_t) buffer, size));
}

/* Hook added by 0002-path-truncate.patch; 6.3.1 truncate() aborted. */
int sys_truncate(const char *path, off_t length)
{
	return unix64_result_errno(call(UNIX64_SYS_TRUNCATE, (uintptr_t) path, length));
}

/* No directory fds yet: only AT_FDCWD names a directory. mode is ignored. */
int sys_unlinkat(int fd, const char *path, int flags)
{
	if (fd != AT_FDCWD) { return ENOTDIR; }
	if (flags & ~AT_REMOVEDIR) { return EINVAL; }
	return unix64_result_errno(call(flags ? UNIX64_SYS_RMDIR : UNIX64_SYS_UNLINK,
		(uintptr_t) path));
}

int sys_rmdir(const char *path)
{
	return unix64_result_errno(call(UNIX64_SYS_RMDIR, (uintptr_t) path));
}

int sys_mkdir(const char *path, mode_t mode)
{
	return unix64_result_errno(call(UNIX64_SYS_MKDIR, (uintptr_t) path, mode));
}

int sys_umask(mode_t mode, mode_t *old)
{
	*old = (mode_t) call(UNIX64_SYS_UMASK, mode);
	return 0;
}

int sys_chmod(const char *path, mode_t mode)
{
	return unix64_result_errno(call(UNIX64_SYS_CHMOD, (uintptr_t) path, mode & 07777));
}

int sys_fchmod(int fd, mode_t mode)
{
	return unix64_result_errno(call(UNIX64_SYS_FCHMOD, fd, mode & 07777));
}

/* There are no symbolic links, so AT_SYMLINK_NOFOLLOW changes nothing. */
int sys_fchmodat(int fd, const char *path, mode_t mode, int flags)
{
	if (flags & ~AT_SYMLINK_NOFOLLOW) { return EINVAL; }
	return fd != AT_FDCWD && *path != '/' ? ENOTSUP : sys_chmod(path, mode);
}

int sys_fchownat(int fd, const char *path, uid_t uid, gid_t gid, int flags)
{
	if (flags & ~(AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH)) { return EINVAL; }
	if ((flags & AT_EMPTY_PATH) && !*path) {
		return unix64_result_errno(call(UNIX64_SYS_FCHOWN, fd, uid, gid));
	}
	if (fd != AT_FDCWD && *path != '/') { return ENOTSUP; }
	return unix64_result_errno(call(UNIX64_SYS_CHOWN, (uintptr_t) path, uid, gid));
}

int sys_faccessat(int fd, const char *path, int mode, int flags)
{
	if ((flags & ~(AT_SYMLINK_NOFOLLOW | AT_EACCESS)) || (mode & ~(R_OK | W_OK | X_OK))) {
		return EINVAL;
	}
	if (fd != AT_FDCWD && *path != '/') { return ENOTSUP; }
	return unix64_result_errno(call(UNIX64_SYS_ACCESS, (uintptr_t) path,
		(mode & R_OK ? UNIX64_ACCESS_READ : 0) | (mode & W_OK ? UNIX64_ACCESS_WRITE : 0) |
		(mode & X_OK ? UNIX64_ACCESS_EXEC : 0) |
		(flags & AT_EACCESS ? UNIX64_ACCESS_EFFECTIVE : 0)));
}

int sys_access(const char *path, int mode) { return sys_faccessat(AT_FDCWD, path, mode, 0); }

int sys_rename(const char *path, const char *new_path)
{
	return unix64_result_errno(call(UNIX64_SYS_RENAME, (uintptr_t) path,
		(uintptr_t) new_path));
}

int sys_link(const char *old_path, const char *new_path)
{
	return unix64_result_errno(call(UNIX64_SYS_LINK, (uintptr_t) old_path,
		(uintptr_t) new_path));
}

int sys_fsync(int fd) { return unix64_result_errno(wait_call(UNIX64_SYS_FSYNC, fd)); }
/* FAT metadata is tiny; data-only sync would save nothing. */
int sys_fdatasync(int fd) { return sys_fsync(fd); }
/* POSIX sync() has no error channel; dirty data stays cached on failure. */
void sys_sync() { (void) call(UNIX64_SYS_SYNC); }

int sys_fork(pid_t *child)
{
	int64_t result = call(UNIX64_SYS_FORK);
	int error = unix64_result_errno(result);
	if (!error) { *child = (pid_t) result; }
	if (!error && result == 0) {
		forked_tid64 = get_current_tcb()->tid;
		forked_kernel_tid64 = sys_futex_tid();
	}
	return error;
}

int sys_waitpid(pid_t pid, int *status, int flags, struct rusage *usage, pid_t *child)
{
	if (usage) { return ENOTSUP; }
	if (flags & ~(WNOHANG | WUNTRACED | WCONTINUED)) { return EINVAL; }
	int64_t result = wait_call(UNIX64_SYS_WAITPID, (int64_t) pid, (uintptr_t) status,
		((flags & WNOHANG) ? UNIX64_WAIT_NOHANG : 0) |
		((flags & WUNTRACED) ? UNIX64_WAIT_UNTRACED : 0) |
		((flags & WCONTINUED) ? UNIX64_WAIT_CONTINUED : 0));
	int error = unix64_result_errno(result);
	if (!error) { *child = (pid_t) result; }
	return error;
}

pid_t sys_getpid() { return (pid_t) call(UNIX64_SYS_GETPID); }
pid_t sys_getppid() { return (pid_t) call(UNIX64_SYS_GETPPID); }

int sys_execve(const char *path, char *const argv[], char *const envp[])
{
	return unix64_result_errno(call(UNIX64_SYS_EXECVE,
		(uintptr_t) path, (uintptr_t) argv, (uintptr_t) envp));
}
}
