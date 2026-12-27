/* POSIX signals, process groups and sessions.
 *
 * A signal is acted on only on the way back to user mode, where the thread
 * holds no kernel lock or buffer: process64_native_return64(). Until then it
 * is a pending bit that interrupts process64_wait_on64() and its relatives.
 */
#include <arch/platform64.h>
#include <console64.h>
#include <kstring64.h>
#include <mtask64.h>
#include <process64.h>
#include <signal64.h>
#include <unix_wait64.h>
#include <user_access64.h>

#define BIT64(name) SIGNAL_BIT64(UNIX64_SIG##name)
#define STOPS64 (BIT64(STOP) | BIT64(TSTP) | BIT64(TTIN) | BIT64(TTOU))
#define DEFAULT_IGNORED64 (BIT64(CHLD) | BIT64(CONT) | BIT64(URG) | BIT64(WINCH))
#define UNSTOPPABLE64 (BIT64(KILL) | BIT64(STOP))
#define INTERNAL_SIGNAL64 32
#define KNOWN_FLAGS64 (UNIX64_SA_NOCLDSTOP | UNIX64_SA_NOCLDWAIT | UNIX64_SA_RESTART | \
	UNIX64_SA_NODEFER | UNIX64_SA_RESETHAND)

static int caught64(const struct SIGNAL_ACTION64 *action)
{
	return action->handler != UNIX64_SIG_DFL && action->handler != UNIX64_SIG_IGN;
}

static int unix64(const struct PROCESS64 *process)
{
	return process != NULL && process->memory->abi == UNIX64_ABI_VERSION;
}

static int alive64(const struct PROCESS64 *process)
{
	return process != NULL && !process->exited && process->started &&
		(process->state == PROCESS_READY64 || process->state == PROCESS_RUNNING64);
}

static struct PROCESS64 *find64(uint32_t pid)
{
	for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
		struct PROCESS64 *process = process64_slot64(i);

		if (process != NULL && process->pid == pid) { return process; }
	}
	return NULL;
}

/* With every frame in use only what needs no handler gets through. */
static uint32_t deliverable64(const struct PROCESS_THREAD64 *thread)
{
	const struct THREAD64_SIGNALS *signals = &thread->signals;
	uint32_t ready = (thread->process->signals.pending | signals->pending) & ~signals->blocked;

	return signals->depth == SIGNAL_FRAMES64 ? ready & UNSTOPPABLE64 : ready;
}

int process64_signal_pending64(const struct PROCESS_THREAD64 *thread)
{
	return deliverable64(thread) != 0;
}

/* Forget pending signals, sent to the process or to one of its threads. */
static void discard64(struct PROCESS64 *process, uint32_t set)
{
	uint64_t irq = platform_irq_save64();

	process->signals.pending &= ~set;
	for (size_t i = 0; i < THREAD64_SLOTS; i++) {
		struct PROCESS_THREAD64 *thread = process64_thread_slot64(i);

		if (thread != NULL && thread->process == process) { thread->signals.pending &= ~set; }
	}
	platform_irq_restore64(irq);
}

/* Default-ignored signals and SIG_IGN; discards what is pending of them. */
static void update_ignored64(struct PROCESS64 *process)
{
	struct PROCESS64_SIGNALS *signals = &process->signals;
	uint32_t ignored = 0;
	uint64_t irq = platform_irq_save64();

	for (unsigned int number = 1; number <= SIGNAL_COUNT64; number++) {
		uintptr_t handler = signals->actions[number - 1].handler;

		if (handler == UNIX64_SIG_IGN || (handler == UNIX64_SIG_DFL &&
			(SIGNAL_BIT64(number) & DEFAULT_IGNORED64))) { ignored |= SIGNAL_BIT64(number); }
	}
	signals->ignored = ignored;
	discard64(process, ignored);
	platform_irq_restore64(irq);
}

void signal64_init(struct PROCESS64 *process)
{
	memset(&process->signals, 0, sizeof(process->signals));
	process->signals.ignored = DEFAULT_IGNORED64;
}

void signal64_fork(const struct PROCESS64 *parent, struct PROCESS64 *child)
{
	uint64_t irq = platform_irq_save64();

	child->signals = parent->signals;
	child->thread.signals = process64_current_thread()->signals;
	child->signals.pending = child->thread.signals.pending = 0;
	child->signals.alarm_duration = child->signals.alarm_interval = 0;
	platform_irq_restore64(irq);
}

void signal64_exec(struct PROCESS64 *process)
{
	struct THREAD64_SIGNALS *signals = &process->thread.signals;

	for (unsigned int i = 0; i < SIGNAL_COUNT64; i++) {
		uintptr_t handler = process->signals.actions[i].handler;

		process->signals.actions[i] = (struct SIGNAL_ACTION64) {
			.handler = handler == UNIX64_SIG_IGN ? UNIX64_SIG_IGN : UNIX64_SIG_DFL
		};
	}
	signals->depth = 0;
	signals->suspended = 0;
	signals->internal_again = 0;
	/* Another thread's exec cut this one's call short; that is not to restart. */
	signals->poll_again = 0;
	signals->restart_number = 0;
	discard64(process, SIGNAL_BIT64(INTERNAL_SIGNAL64));
	signals->blocked &= ~SIGNAL_BIT64(INTERNAL_SIGNAL64);
	update_ignored64(process);
}

void signal64_notify_parent(const struct PROCESS64 *child, int job)
{
	uint64_t irq = platform_irq_save64();
	struct PROCESS64 *parent = find64(child->parent_pid);

	if (parent != NULL && !(job && (parent->signals.actions[UNIX64_SIGCHLD - 1].flags &
		UNIX64_SA_NOCLDSTOP))) { signal64_send(parent, UNIX64_SIGCHLD); }
	if (parent != NULL) { process64_wake_parent64(parent); }
	platform_irq_restore64(irq);
}

/* `only` is the one thread that may take it, or NULL for any. */
static void send64(struct PROCESS64 *process, struct PROCESS_THREAD64 *only,
	unsigned int number)
{
	uint64_t irq = platform_irq_save64();
	uint32_t bit = SIGNAL_BIT64(number);
	int ignored, woken = 0;

	if (!alive64(process) || !unix64(process)) { goto out; }
	/* Continuing happens at once, even if SIGCONT is blocked or ignored. */
	if (number == UNIX64_SIGCONT) { discard64(process, STOPS64); }
	if (bit & STOPS64) { discard64(process, BIT64(CONT)); }
	if (process->stopped && (number == UNIX64_SIGCONT || number == UNIX64_SIGKILL)) {
		process->stopped = 0;
		if (number == UNIX64_SIGCONT) {
			process->job_status = UNIX64_WAIT_CONTINUED_STATUS;
			signal64_notify_parent(process, 1);
		}
		woken = 1;
	}
	/* A blocked signal waits: its action may change before it is let in. */
	ignored = (process->signals.ignored & bit) != 0;
	for (size_t i = 0; i < THREAD64_SLOTS && ignored; i++) {
		struct PROCESS_THREAD64 *thread = process64_thread_slot64(i);

		if (thread != NULL && thread->process == process && !thread->exited &&
			(only == NULL || only == thread) && (thread->signals.blocked & bit)) { ignored = 0; }
	}
	if (!ignored) { *(only != NULL ? &only->signals.pending : &process->signals.pending) |= bit; }
	/* One thread is enough for a signal, but all of them stopped. */
	for (size_t i = 0; i < THREAD64_SLOTS; i++) {
		struct PROCESS_THREAD64 *thread = process64_thread_slot64(i);

		if (thread == NULL || thread->process != process || thread->task == NULL ||
			thread->exited || (!woken && !(deliverable64(thread) & bit))) { continue; }
		(void) task_run64(thread->task, -1, 0);
		if (!woken) { break; }
	}
out:
	platform_irq_restore64(irq);
}

void signal64_send(struct PROCESS64 *process, unsigned int number)
{
	send64(process, NULL, number);
}

void signal64_send_thread(struct PROCESS_THREAD64 *thread, unsigned int number)
{
	send64(thread->process, thread, number);
}

int signal64_send_group(uint32_t pgid, unsigned int number)
{
	uint64_t irq = platform_irq_save64();
	int status = -3;

	for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
		struct PROCESS64 *process = process64_slot64(i);

		if (process == NULL || process->pgid != pgid ||
			(alive64(process) && !unix64(process))) { continue; }
		status = 0;
		if (number != 0) { signal64_send(process, number); }
	}
	platform_irq_restore64(irq);
	return status;
}

/* No member has a parent in the same session but outside the group, so nobody
 * would continue it. Caller holds irq-save.
 */
static int orphaned64(uint32_t pgid, uint32_t sid)
{
	for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
		struct PROCESS64 *process = process64_slot64(i);
		struct PROCESS64 *parent;

		if (process == NULL || process->pgid != pgid || !alive64(process)) { continue; }
		parent = find64(process->parent_pid);
		if (alive64(parent) && parent->sid == sid && parent->pgid != pgid) { return 0; }
	}
	return 1;
}

int signal64_background(const struct PROCESS64 *process, unsigned int number)
{
	uint32_t bit = SIGNAL_BIT64(number);

	if ((process64_current_thread()->signals.blocked | process->signals.ignored) & bit) {
		return number == UNIX64_SIGTTOU ? 0 : -5;
	}
	/* The stop would be void, and trying again would never end. */
	if (orphaned64(process->pgid, process->sid)) { return -5; }
	(void) signal64_send_group(process->pgid, number);
	return -4;
}

void signal64_orphans(const struct PROCESS64 *leaver)
{
	uint64_t irq = platform_irq_save64();

	for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
		struct PROCESS64 *process = process64_slot64(i);

		/* Its children now belong to init. */
		if (process == NULL || !process->stopped || process->sid != leaver->sid ||
			(process->pgid != leaver->pgid && process->parent_pid != 1) ||
			!orphaned64(process->pgid, process->sid)) { continue; }
		(void) signal64_send_group(process->pgid, UNIX64_SIGHUP);
		(void) signal64_send_group(process->pgid, UNIX64_SIGCONT);
	}
	platform_irq_restore64(irq);
}

int signal64_fault(int status, unsigned int number)
{
	struct PROCESS64 *process = process64_current();
	struct THREAD64_SIGNALS *signals = &process64_current_thread()->signals;
	uint32_t bit = SIGNAL_BIT64(number);

	/* A blocked or ignored fault would only repeat. */
	if (unix64(process) && caught64(&process->signals.actions[number - 1]) &&
		!(signals->blocked & bit) && signals->depth < SIGNAL_FRAMES64) {
		uint64_t irq = platform_irq_save64();

		signals->pending |= bit;
		platform_irq_restore64(irq);
		return 0;
	}
	process64_terminate_current(status, number);
	return 1;
}

void signal64_interrupted(uint64_t number, uint64_t argument)
{
	struct THREAD64_SIGNALS *signals = &process64_current_thread()->signals;

	/* A background TTY_CONTROL is stopped by SIGTTOU before it does anything.
	 * FUTEX_WAIT would start its timeout over, so it reports EINTR. */
	if (number == UNIX64_SYS_READ || number == UNIX64_SYS_WRITE ||
		number == UNIX64_SYS_WAITPID || number == UNIX64_SYS_SIGSUSPEND ||
		number == UNIX64_SYS_TTY_CONTROL || number == UNIX64_SYS_POLL ||
		number == UNIX64_SYS_ACCEPT || number == UNIX64_SYS_CONNECT ||
		number == UNIX64_SYS_SEND || number == UNIX64_SYS_RECEIVE) {
		signals->restart_number = number;
		signals->restart_argument = argument;
	}
}

static int enter64(struct PROCESS_THREAD64 *thread, unsigned int number, void *frame,
	void *fp, int zero_result)
{
	struct THREAD64_SIGNALS *signals = &thread->signals;
	struct SIGNAL_ACTION64 *action = &thread->process->signals.actions[number - 1];
	struct SIGNAL_FRAME64 *saved = &signals->frames[signals->depth];
	int status = platform_user_signal_enter64(&saved->context, frame, fp, number,
		action->handler, action->restorer, &saved->return_sp, zero_result);

	if (status != 0) { return status; }
	saved->blocked = signals->suspended ? signals->resume_blocked : signals->blocked;
	signals->suspended = 0;
	signals->poll_again = 0;
	/* That handler may return to a call that is made again, unseen by this one. */
	if (number == INTERNAL_SIGNAL64 && signals->depth > 0) { signals->internal_again = 1; }
	signals->depth++;
	signals->blocked |= action->mask;
	if (!(action->flags & UNIX64_SA_NODEFER)) { signals->blocked |= SIGNAL_BIT64(number); }
	if (action->flags & UNIX64_SA_RESETHAND) {
		*action = (struct SIGNAL_ACTION64) {0};
		update_ignored64(thread->process);
	}
	return 0;
}

/* Sleep where the thread holds nothing while its process is stopped: until
 * SIGCONT, SIGKILL, a close or the end of the process.
 */
static void stay_stopped64(struct PROCESS_THREAD64 *thread)
{
	struct TASK64 *task = task_now64();
	uint64_t irq = platform_irq_save64();

	while (thread->process->stopped && !process64_ending64(thread) &&
		!console64_close_requested(thread->process->console)) {
		if (task_sleep_prepare64(task) != 0 || task_sleep_commit64(task) != 0) { break; }
	}
	thread->process->stopped = 0;
	platform_irq_restore64(irq);
}

/* The other threads follow as they come to user mode; one that sleeps in a
 * call may finish it first.
 */
static void stop64(struct PROCESS_THREAD64 *thread, unsigned int number)
{
	struct PROCESS64 *process = thread->process;
	uint64_t irq = platform_irq_save64();

	/* A terminal stop needs somebody who could continue the group. */
	if (number == UNIX64_SIGSTOP || !orphaned64(process->pgid, process->sid)) {
		process->stopped = 1;
		process->job_status = (int) (number << 8 | 0x7f);
		signal64_notify_parent(process, 1);
	}
	platform_irq_restore64(irq);
	stay_stopped64(thread);
}

int process64_native_return64(void *frame, void *fp)
{
	struct PROCESS64 *process = process64_current();
	struct PROCESS_THREAD64 *thread = process64_current_thread();
	int user = platform_user_mode64(frame);
	struct THREAD64_SIGNALS *signals;
	uint64_t restart;

	if (process64_return_to_user64(user)) { return 1; }
	/* Kernel IRQ frames, which may own locks and pinned buffers, must always
	 * finish their original continuation.
	 */
	if (!user || !unix64(process)) { return 0; }
	signals = &thread->signals;
	restart = signals->restart_number;
	signals->restart_number = 0;
	while (signals->depth > 0 &&
		platform_user_stack64(frame) > signals->frames[signals->depth - 1].return_sp) {
		signals->depth--;
	}
	for (;;) {
		uint32_t ready = deliverable64(thread);
		unsigned int number = ready & BIT64(KILL) ? UNIX64_SIGKILL :
			(unsigned int) __builtin_ctz(ready | 1U << 31) + 1;
		struct SIGNAL_ACTION64 *action = &process->signals.actions[number - 1];
		uint64_t irq;

		/* Another thread took the stop. */
		if (process->stopped) {
			stay_stopped64(thread);
			if (process64_return_to_user64(1)) { return 1; }
			continue;
		}
		if (ready == 0) { break; }
		irq = platform_irq_save64();
		*(signals->pending & SIGNAL_BIT64(number) ? &signals->pending :
			&process->signals.pending) &= ~SIGNAL_BIT64(number);
		platform_irq_restore64(irq);
		if (process->signals.ignored & SIGNAL_BIT64(number)) { continue; }
		if (!caught64(action)) {
			if (!(SIGNAL_BIT64(number) & STOPS64)) {
				process64_terminate_current(128 + (int) number, number);
				return 1;
			}
			stop64(thread, number);
			if (process64_return_to_user64(1)) { return 1; }
			continue;
		}
		/* The interrupted call is made again after the handler, or fails. */
		if (restart != 0 && restart != UNIX64_SYS_SIGSUSPEND && restart != UNIX64_SYS_POLL &&
			(action->flags & UNIX64_SA_RESTART)) {
			platform_user_restart64(frame, restart, signals->restart_argument);
		}
		restart = 0;
		if (enter64(thread, number, frame, fp, 0) != 0) {
			process64_terminate_current(PROCESS64_EXIT_FAULT_BASE + 11, UNIX64_SIGSEGV);
			return 1;
		}
	}
	/* Nothing ran, for example across a stop: the call never ended. */
	if (restart != 0) {
		signal64_mask_end64();
		signals->poll_again = restart == UNIX64_SYS_POLL;
		platform_user_restart64(frame, restart, signals->restart_argument);
	}
	return 0;
}

static int executable64(uintptr_t address)
{
	return address_space_validate64(process64_current()->memory->space, address, 1,
		USER_EXEC64) == 0;
}

int64_t signal64_action(uint64_t number, const void *input, void *output)
{
	struct PROCESS64 *process = process64_current();
	struct UNIX_SIGACTION64 wire, old;
	struct SIGNAL_ACTION64 *action;
	uint64_t irq;

	if (number == 0 || number >= SIGNAL_COUNT64 ||
		(SIGNAL_BIT64(number) & UNSTOPPABLE64)) { return -22; }
	action = &process->signals.actions[number - 1];
	if (input != NULL) {
		if (copy_from_user64(&wire, input, sizeof(wire)) != 0) { return -14; }
		if (wire.flags & ~KNOWN_FLAGS64) { return -22; }
		if (wire.handler != UNIX64_SIG_DFL && wire.handler != UNIX64_SIG_IGN &&
			(!executable64(wire.handler) || !executable64(wire.restorer))) { return -14; }
	}
	if (output != NULL) {
		irq = platform_irq_save64();
		old = (struct UNIX_SIGACTION64) {
			.handler = action->handler, .restorer = action->restorer,
			.mask = action->mask, .flags = action->flags,
		};
		platform_irq_restore64(irq);
		if (copy_to_user64(output, &old, sizeof(old)) != 0) { return -14; }
	}
	if (input != NULL) {
		irq = platform_irq_save64();
		*action = (struct SIGNAL_ACTION64) {
			.handler = wire.handler, .restorer = wire.restorer,
			.mask = wire.mask & ~(UNSTOPPABLE64 | SIGNAL_BIT64(INTERNAL_SIGNAL64)),
			.flags = wire.flags,
		};
		update_ignored64(process);
		platform_irq_restore64(irq);
	}
	return 0;
}

void signal64_tick64(void)
{
	uint64_t irq = platform_irq_save64();

	for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
		struct PROCESS64 *process = process64_slot64(i);
		struct PROCESS64_SIGNALS *signals;

		if (!alive64(process)) { continue; }
		signals = &process->signals;
		if (signals->alarm_duration == 0 ||
			unix_ticks64() - signals->alarm_start < signals->alarm_duration) { continue; }
		signals->alarm_start = unix_ticks64();
		signals->alarm_duration = signals->alarm_interval;
		signal64_send(process, UNIX64_SIGALRM);
	}
	platform_irq_restore64(irq);
}

static struct UNIX_TIMESPEC64 ticks_time64(uint64_t ticks)
{
	return (struct UNIX_TIMESPEC64) {
		(int64_t) (ticks / 100), (int64_t) (ticks % 100 * UNIX_TICK_NS64)
	};
}

int64_t signal64_itimer(const void *input, void *output)
{
	struct PROCESS64_SIGNALS *signals = &process64_current()->signals;
	struct UNIX_ITIMER64 wire;
	uint64_t duration = 0, interval = 0, left, irq;

	if (input != NULL) {
		if (copy_from_user64(&wire, input, sizeof(wire)) != 0) { return -14; }
		if (unix_time_ticks64(&wire.value, &duration) != 0 ||
			unix_time_ticks64(&wire.interval, &interval) != 0) { return -22; }
		/* The current tick is partly over; it does not count. */
		if (duration != 0) { duration++; }
	}
	irq = platform_irq_save64();
	left = signals->alarm_duration;
	if (left != 0) {
		uint64_t gone = unix_ticks64() - signals->alarm_start;

		/* Without that extra tick, but never zero while it runs. */
		left = left > gone + 1 ? left - gone - 1 : 1;
	}
	wire.value = ticks_time64(left);
	wire.interval = ticks_time64(signals->alarm_interval);
	if (input != NULL) {
		signals->alarm_start = unix_ticks64();
		signals->alarm_duration = duration;
		signals->alarm_interval = interval;
	}
	platform_irq_restore64(irq);
	return output != NULL && copy_to_user64(output, &wire, sizeof(wire)) != 0 ? -14 : 0;
}

int64_t signal64_pending(void)
{
	const struct PROCESS_THREAD64 *thread = process64_current_thread();

	return (thread->process->signals.pending | thread->signals.pending) & thread->signals.blocked;
}

int64_t signal64_mask(uint64_t how, uint64_t mask)
{
	struct THREAD64_SIGNALS *signals = &process64_current_thread()->signals;
	uint32_t internal = SIGNAL_BIT64(INTERNAL_SIGNAL64);
	uint32_t old = signals->blocked;
	uint32_t set = (uint32_t) mask & ~(UNSTOPPABLE64 | internal);

	if (how > UNIX64_SIG_SETMASK) { return -22; }
	signals->blocked = how == UNIX64_SIG_BLOCK ? old | set :
		how == UNIX64_SIG_UNBLOCK ? old & ~set : (old & internal) | set;
	return old & ~internal;
}

void signal64_mask_begin64(uint64_t mask)
{
	struct THREAD64_SIGNALS *signals = &process64_current_thread()->signals;

	signals->resume_blocked = signals->blocked;
	signals->suspended = 1;
	(void) signal64_mask(UNIX64_SIG_SETMASK, mask);
}

void signal64_mask_end64(void)
{
	struct THREAD64_SIGNALS *signals = &process64_current_thread()->signals;

	if (signals->suspended) { signals->blocked = signals->resume_blocked; }
	signals->suspended = 0;
}

int64_t signal64_suspend(uint64_t mask)
{
	uint64_t irq;
	int status;

	signal64_mask_begin64(mask);
	irq = platform_irq_save64();
	do { status = process64_wait_on64(process64_current_thread()); } while (status == 0);
	platform_irq_restore64(irq);
	return status;
}

int64_t signal64_kill(int64_t pid, uint64_t number)
{
	struct PROCESS64 *self = process64_current();
	uint32_t group = pid == 0 ? self->pgid : pid < -1 ? (uint32_t) -pid : 0;
	uint64_t irq;
	int status = -3;

	if (number >= SIGNAL_COUNT64) { return -22; }
	if (pid < -INT32_MAX) { return -3; }
	/* Kernel init and legacy programs take no signals. */
	if (pid == 1) { return -1; }
	irq = platform_irq_save64();
	for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
		struct PROCESS64 *process = process64_slot64(i);

		if (process == NULL || (group != 0 ? process->pgid != group :
			pid == -1 ? process == self : process->pid != pid)) { continue; }
		/* A zombie has given its image away, so ask only the living. */
		if (alive64(process) && !unix64(process)) {
			if (pid > 0) { status = -1; }
			continue;
		}
		/* Of several it is enough to reach one. */
		if (!credentials64_may_signal(process, (unsigned int) number)) {
			if (status != 0) { status = -1; }
			continue;
		}
		status = 0;
		if (number != 0) { signal64_send(process, (unsigned int) number); }
	}
	platform_irq_restore64(irq);
	return status;
}

int64_t signal64_kill_thread(int64_t tid, uint64_t number)
{
	struct PROCESS64 *process = process64_current();
	uint64_t irq;
	int status = -3;

	if (tid <= 0 || number > INTERNAL_SIGNAL64 || (number == INTERNAL_SIGNAL64 &&
		process->signals.actions[number - 1].handler == 0)) { return -22; }
	irq = platform_irq_save64();
	for (size_t i = 0; i < THREAD64_SLOTS; i++) {
		struct PROCESS_THREAD64 *thread = process64_thread_slot64(i);

		if (thread == NULL || thread->process != process || thread->tid != tid ||
			thread->exited) { continue; }
		if (number != 0) { signal64_send_thread(thread, (unsigned int) number); }
		status = 0;
	}
	platform_irq_restore64(irq);
	return status;
}

int process64_signal_set64(uintptr_t handler, uintptr_t restorer)
{
	struct PROCESS64 *process = process64_current();

	if (!unix64(process)) { return -38; }
	if ((handler == 0) != (restorer == 0)) { return -22; }
	if (handler != 0 && (!executable64(handler) || !executable64(restorer))) { return -14; }
	process->signals.actions[INTERNAL_SIGNAL64 - 1] = (struct SIGNAL_ACTION64) {
		.handler = handler, .restorer = restorer
	};
	if (handler == 0) { discard64(process, SIGNAL_BIT64(INTERNAL_SIGNAL64)); }
	return 0;
}

int process64_signal_send64(int64_t pid)
{
	uint64_t irq;
	struct PROCESS64 *process;
	int status = 0;

	if (pid <= 1 || pid > INT32_MAX) { return -22; }
	irq = platform_irq_save64();
	process = find64((uint32_t) pid);
	if (!alive64(process)) { status = -3; }
	else if (!credentials64_may_signal(process, INTERNAL_SIGNAL64)) { status = -1; }
	else if (process->signals.actions[INTERNAL_SIGNAL64 - 1].handler == 0) { status = -22; }
	else { signal64_send(process, INTERNAL_SIGNAL64); }
	platform_irq_restore64(irq);
	return status;
}

int process64_signal_user64(uint64_t number, void *frame, void *fp)
{
	struct PROCESS64 *process = process64_current();
	struct THREAD64_SIGNALS *signals;
	struct SIGNAL_FRAME64 *saved;
	int status;

	if (!unix64(process)) { return -38; }
	signals = &process64_current_thread()->signals;
	if (number == UNIX64_SYS_SIGNAL_RETURN) {
		if (signals->depth == 0) { return -22; }
		saved = &signals->frames[signals->depth - 1];
		status = platform_user_signal_restore64(&saved->context, frame, fp, saved->return_sp);
		if (status == 0) {
			signals->blocked = saved->blocked;
			signals->depth--;
			if (signals->depth == 0 && signals->internal_again) {
				uint64_t irq = platform_irq_save64();

				signals->internal_again = 0;
				signals->pending |= SIGNAL_BIT64(INTERNAL_SIGNAL64);
				platform_irq_restore64(irq);
			}
		}
		return status;
	}
	if (number != UNIX64_SYS_SIGNAL_RAISE) { return -38; }
	if ((signals->blocked & SIGNAL_BIT64(INTERNAL_SIGNAL64)) ||
		signals->depth == SIGNAL_FRAMES64) { return -16; }
	if (process->signals.actions[INTERNAL_SIGNAL64 - 1].handler == 0) { return -22; }
	return enter64(process64_current_thread(), INTERNAL_SIGNAL64, frame, fp, 1);
}

/* Caller holds irq-save. Zero names the caller. */
static struct PROCESS64 *subject64(int64_t pid)
{
	if (pid == 0) { return process64_current(); }
	return pid < 0 || pid > INT32_MAX ? NULL : find64((uint32_t) pid);
}

int64_t job64_setpgid(int64_t pid, int64_t pgid)
{
	struct PROCESS64 *self = process64_current();
	struct PROCESS64 *process;
	uint64_t irq;
	int status = 0;

	if (pgid < 0 || pgid > INT32_MAX) { return -22; }
	irq = platform_irq_save64();
	process = subject64(pid);
	if (process == NULL || (process != self && process->parent_pid != self->pid)) {
		status = -3;
	} else if (process != self && process->execed) {
		status = -13;
	} else if (process->sid != self->sid || process->sid == process->pid) {
		status = -1;
	} else {
		int found = 0;

		if (pgid == 0) { pgid = process->pid; }
		for (size_t i = 0; i < PROCESS64_MAX - 1 && !found; i++) {
			struct PROCESS64 *member = process64_slot64(i);

			found = member != NULL && member->pgid == pgid && member->sid == self->sid;
		}
		if (!found && pgid != process->pid) { status = -1; }
		else { process->pgid = (uint32_t) pgid; }
	}
	platform_irq_restore64(irq);
	return status;
}

int job64_check_group(uint64_t pgid, uint32_t sid)
{
	if (pgid == 0 || pgid > INT32_MAX) { return -22; }
	for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
		struct PROCESS64 *process = process64_slot64(i);

		if (process != NULL && process->pgid == pgid && process->sid == sid) { return 0; }
	}
	return -1;
}

static int64_t identity64(int64_t pid, int session)
{
	uint64_t irq = platform_irq_save64();
	struct PROCESS64 *process = subject64(pid);
	int64_t result = -3;

	if (process != NULL) { result = session ? process->sid : process->pgid; }
	platform_irq_restore64(irq);
	return result;
}

int64_t job64_getpgid(int64_t pid) { return identity64(pid, 0); }
int64_t job64_getsid(int64_t pid) { return identity64(pid, 1); }

int64_t job64_setsid(void)
{
	struct PROCESS64 *self = process64_current();
	uint64_t irq = platform_irq_save64();
	int64_t status = self->pid;

	/* A group must stay within one session. */
	for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
		struct PROCESS64 *process = process64_slot64(i);

		if (process != NULL && process->pgid == self->pid) { status = -1; }
	}
	if (status > 0) {
		self->sid = self->pgid = self->pid;
		/* It leaves the window with the session, and outlives both. */
		self->console = NULL;
	}
	platform_irq_restore64(irq);
	return status;
}
