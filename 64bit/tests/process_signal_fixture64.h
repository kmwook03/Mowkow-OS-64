#ifndef MOWKOW64_PROCESS_SIGNAL_FIXTURE64_H
#define MOWKOW64_PROCESS_SIGNAL_FIXTURE64_H

#ifdef TEST_AS_AARCH64
#define NATIVE_FRAME64 ARCH64_EXCEPTION_FRAME
#define FRAME_PC64 elr
#define FRAME_SP64 sp_el0
#define FRAME_ARG64 x[0]
#define FRAME_WHERE64 x[1]
#define FRAME_RESULT64 x[0]
#define SYSCALL_SIZE64 4
#else
#define NATIVE_FRAME64 INTERRUPT_FRAME64
#define FRAME_PC64 rip
#define FRAME_SP64 rsp
#define FRAME_ARG64 rdi
#define FRAME_WHERE64 rsi
#define FRAME_RESULT64 rax
#define SYSCALL_SIZE64 2
#endif
#define BITS64(number) SIGNAL_BIT64(UNIX64_SIG##number)

/* A started UNIX process without an image: enough to send signals to. */
static struct PROCESS64 *actor64(struct PROCESS64 *parent)
{
	struct PROCESS64 *process = NULL;

	assert(process64_reserve_child(parent, &process) == 0);
	process->memory->abi = UNIX64_ABI_VERSION;
	process->state = PROCESS_RUNNING64;
	process->started = 1;
	return process;
}

static void vanish64(struct PROCESS64 *process)
{
	process->state = PROCESS_FREE64;
}

static void continue64(struct PROCESS64 *process)
{
	assert(process->stopped && process->job_status == (UNIX64_SIGTSTP << 8 | 0x7f));
	/* Neither wakes it, and a later stop is not kept past the continue. */
	signal64_send(process, UNIX64_SIGTSTP);
	signal64_send(process, UNIX64_SIGWINCH);
	assert(process->stopped);
	signal64_send(process, UNIX64_SIGCONT);
	assert(!process->stopped && process->signals.pending == 0);
}

static void close_stopped64(struct PROCESS64 *process) { closing_console64 = process->console; }
static void no_stop64(struct PROCESS64 *process) { (void) process; assert(0); }

static void jobs64(void)
{
	struct PROCESS64 *shell = actor64(NULL), *other = actor64(NULL);
	struct PROCESS64 *first = actor64(shell), *second = actor64(shell);
	struct TASK64 task = {.process = shell}, *saved = current_task64;
	struct NATIVE_FRAME64 frame = {0};
	int32_t pid = 0, status = 0;

#ifndef TEST_AS_AARCH64
	frame.cs = 0x33;
#endif
	current_task64 = &task;
	shell->thread.task = &task;
	/* A kernel-started program leads its session; children stay in it. */
	assert(shell->sid == shell->pid && shell->pgid == shell->pid);
	assert(first->pgid == shell->pid && first->sid == shell->pid);
	assert(job64_getpgid(0) == shell->pid && job64_getsid(first->pid) == shell->pid);
	assert(job64_getpgid(PROCESS64_PID_MAX) == -3 && job64_getsid(-1) == -3);
	assert(job64_setsid() == -1 && job64_setpgid(0, 0) == -1);
	assert(job64_setpgid(first->pid, -1) == -22);
	assert(job64_setpgid(other->pid, 0) == -3);
	assert(job64_setpgid(first->pid, second->pid) == -1);
	assert(job64_setpgid(first->pid, 0) == 0 && first->pgid == first->pid);
	assert(job64_setpgid(second->pid, first->pid) == 0 && second->pgid == first->pid);
	second->execed = 1;
	assert(job64_setpgid(second->pid, 0) == -13);
	/* The group's name stays taken after its leader is gone. */
	uint32_t group = first->pid;

	vanish64(first);
	assert(pid_taken64(group) && signal64_kill(-(int64_t) group, 0) == 0);
	next_pid = group;
	first = actor64(shell);
	assert(first->pid != group);
	assert(job64_setpgid(first->pid, group) == 0);

	/* Who gets a signal. */
	assert(signal64_kill(first->pid, 32) == -22 && signal64_kill(1, 0) == -1);
	assert(signal64_kill(PROCESS64_PID_MAX, 0) == -3 && signal64_kill(-77777, 0) == -3);
	assert(signal64_kill(INT64_MIN, 0) == -3);
	assert(signal64_kill(-(int64_t) group, UNIX64_SIGTERM) == 0);
	assert(first->signals.pending == BITS64(TERM) && second->signals.pending == BITS64(TERM));
	assert(shell->signals.pending == 0 && other->signals.pending == 0);
	assert(signal64_kill(-1, UNIX64_SIGINT) == 0 && shell->signals.pending == 0);
	assert(other->signals.pending == BITS64(INT) && (first->signals.pending & BITS64(INT)));
	other->memory->abi = 0;
	assert(signal64_kill(other->pid, 0) == -1);
	other->memory->abi = UNIX64_ABI_VERSION;
	first->signals.pending = second->signals.pending = 0;
	/* Dropped when ignored, unless blocked: then its action may change. */
	signal64_send(first, UNIX64_SIGCHLD);
	assert(first->signals.pending == 0);
	first->thread.signals.blocked = BITS64(CHLD) | BITS64(TERM);
	signal64_send(first, UNIX64_SIGCHLD);
	signal64_send(first, UNIX64_SIGTERM);
	assert(first->signals.pending == (BITS64(CHLD) | BITS64(TERM)));
	assert(!process64_signal_pending64(&first->thread));
	first->signals.pending = first->thread.signals.blocked = 0;

	/* Terminal stop: reported once, ended by SIGCONT, reported once. */
	task.process = first;
	first->thread.task = &task;
	signal64_send(first, UNIX64_SIGTSTP);
	assert(process64_signal_pending64(&first->thread));
	stop_sleep64 = continue64;
	irq_off64 = 1;
	assert(process64_native_return64(&frame, NULL) == 0 && !first->exited);
	irq_off64 = 0;
	assert(first->job_status == UNIX64_WAIT_CONTINUED_STATUS);
	task.process = shell;
	assert(process64_wait_child(shell, -(int32_t) group, PROCESS64_WAIT_NOHANG |
		PROCESS64_WAIT_UNTRACED, &pid, &status) == 0 && pid == 0);
	assert(process64_wait_child(shell, first->pid, PROCESS64_WAIT_CONTINUED, &pid,
		&status) == 0 && pid == (int32_t) first->pid && status == 0xffff);
	first->job_status = UNIX64_SIGTTIN << 8 | 0x7f;
	assert(process64_wait_child(shell, -(int32_t) group, PROCESS64_WAIT_UNTRACED, &pid,
		&status) == 0 && status == (UNIX64_SIGTTIN << 8 | 0x7f));
	assert(first->job_status == 0 && first->state == PROCESS_RUNNING64);
	/* No member of the caller's own group. */
	assert(process64_wait_child(shell, 0, 0, &pid, &status) == -10);
	/* A closed console ends a stopped process. */
	task.process = first;
	first->console = (struct CONSOLE64 *) &console_tokens64[0];
	signal64_send(first, UNIX64_SIGSTOP);
	stop_sleep64 = close_stopped64;
	irq_off64 = 1;
	assert(process64_native_return64(&frame, NULL) == 1 && first->exited);
	irq_off64 = 0;
	assert(first->wait_status == 15);
	closing_console64 = NULL;
	first->exited = 0;

	/* Stop signals are void in a group nobody could continue. */
	first->parent_pid = second->parent_pid = 1;
	signal64_send(first, UNIX64_SIGTTOU);
	stop_sleep64 = no_stop64;
	irq_off64 = 1;
	assert(process64_native_return64(&frame, NULL) == 0 && first->signals.pending == 0);
	irq_off64 = 0;
	stop_sleep64 = NULL;
	/* The shell's exit hangs up and continues the group it left stopped. */
	second->stopped = 1;
	shell->state = PROCESS_REAP64;
	signal64_orphans(shell);
	assert(!second->stopped && second->signals.pending == BITS64(HUP));
	assert(first->signals.pending == BITS64(HUP) && other->signals.pending == BITS64(INT));
	shell->state = PROCESS_RUNNING64;

	/* A parent that ignores SIGCHLD leaves no zombie to wait for. */
	first->thread.task = NULL;
	first->parent_pid = second->parent_pid = shell->pid;
	assert(process_finish64(second) == 0 && second->parent_pid == shell->pid);
	shell->signals.actions[UNIX64_SIGCHLD - 1].handler = UNIX64_SIG_IGN;
	assert(process_finish64(first) == 0 && first->parent_pid == 1);
	process64_collect();
	assert(first->state == PROCESS_FREE64 && second->state == PROCESS_ZOMBIE64);
	vanish64(second); vanish64(shell); vanish64(other);
	current_task64 = saved;
	assert(!irq_off64);
}

static void act64(struct PROCESS64 *process, unsigned int number, uint64_t handler,
	uint32_t mask, uint32_t flags)
{
	struct UNIX_SIGACTION64 *wire = (void *) process->memory->heap_backing;

	*wire = (struct UNIX_SIGACTION64) {handler, 0x401200, mask, flags};
	assert(signal64_action(number, (void *) process->memory->heap.base, NULL) == 0);
}

/* A timer runs out once, or again and again, and says what is left of it. */
static void alarms64(struct PROCESS64 *process, struct UNIX_ITIMER64 *wire, void *user)
{
	uint32_t *pending = &process->signals.pending;

	act64(process, UNIX64_SIGALRM, 0x401100, 0, 0);
	*wire = (struct UNIX_ITIMER64) {.value = {-1, 0}};
	assert(signal64_itimer(user, NULL) == -22);
	*wire = (struct UNIX_ITIMER64) {.interval = {0, 1000000000}, .value = {1, 0}};
	assert(signal64_itimer(user, NULL) == -22 && signal64_itimer((void *) 8, NULL) == -14);
	*wire = (struct UNIX_ITIMER64) {.interval = {0, 20000000}, .value = {1, 1}};
	now64 = UINT64_MAX - 50;
	assert(signal64_itimer(user, user) == 0 && wire->value.seconds == 0 &&
		wire->value.nanoseconds == 0 && wire->interval.nanoseconds == 0);
	assert(signal64_itimer(NULL, (void *) 8) == -14);
	assert(signal64_itimer(NULL, user) == 0 && wire->value.seconds == 1 &&
		wire->value.nanoseconds == 10000000 && wire->interval.nanoseconds == 20000000);
	now64 += 101; process64_wake_tick64();
	assert(*pending == 0 && signal64_itimer(NULL, user) == 0);
	assert(wire->value.seconds == 0 && wire->value.nanoseconds == 10000000);
	now64++; process64_wake_tick64();
	assert(*pending == BITS64(ALRM));
	*pending = 0;
	now64++; process64_wake_tick64(); assert(*pending == 0);
	now64++; process64_wake_tick64(); assert(*pending == BITS64(ALRM));
	*pending = 0;
	/* Exec keeps it and fork does not hand it on. */
	signal64_fork(process, &process_table[PROCESS64_MAX - 2]);
	assert(process_table[PROCESS64_MAX - 2].signals.alarm_duration == 0);
	signal64_init(&process_table[PROCESS64_MAX - 2]);
	*wire = (struct UNIX_ITIMER64) {0};
	assert(signal64_itimer(user, NULL) == 0);
	now64 += 1000; process64_wake_tick64(); assert(*pending == 0);
}

static int deliver64(struct NATIVE_FRAME64 *frame, unsigned char *fp)
{
	irq_off64 = 1;
	int status = process64_native_return64(frame, fp);

	irq_off64 = 0;
	return status;
}

/* `process` is current, exec'd, and has its address space installed. */
/* The internal signal learns where it struck, and strikes once more behind a
 * handler that it interrupted.
 */
static void struck64(struct PROCESS64 *process, struct NATIVE_FRAME64 *frame, unsigned char *fp)
{
	struct THREAD64_SIGNALS *signals = &process->thread.signals;
	uintptr_t where = frame->FRAME_PC64;

	act64(process, UNIX64_SIGTERM, 0x401100, 0, 0);
	assert(process64_signal_set64(0x401140, 0x401200) == 0);
	for (unsigned int depth = 0; depth < 2; depth++) {
		if (depth) { signal64_send(process, UNIX64_SIGTERM); }
		signal64_send_thread(&process->thread, 32);
		assert(deliver64(frame, fp) == 0 && signals->depth == 1 + depth);
		assert(frame->FRAME_ARG64 == 32 && frame->FRAME_WHERE64 == (depth ? 0x401100 : where));
		while (signals->depth > 0) {
			assert(signals->pending == 0);
			frame->FRAME_SP64 = signals->frames[signals->depth - 1].return_sp;
			assert(process64_signal_user64(UNIX64_SYS_SIGNAL_RETURN, frame, fp) == 0);
		}
		assert(signals->pending == (depth ? SIGNAL_BIT64(32) : 0));
	}
	assert(deliver64(frame, fp) == 0 && signals->depth == 1 && frame->FRAME_WHERE64 == where);
	frame->FRAME_SP64 = signals->frames[0].return_sp;
	assert(process64_signal_user64(UNIX64_SYS_SIGNAL_RETURN, frame, fp) == 0);
	assert(signals->pending == 0 && frame->FRAME_PC64 == where);
	assert(process64_signal_set64(0, 0) == 0);
}

static void signal_delivery64(struct PROCESS64 *process)
{
	struct THREAD64_SIGNALS *signals = &process->thread.signals;
	const uintptr_t top = process->memory->stack.base + process->memory->stack.size;
	const uint64_t user = process->memory->heap.base;
	struct UNIX_SIGACTION64 *wire = (void *) process->memory->heap_backing;
	struct NATIVE_FRAME64 start = {.FRAME_PC64 = 0x401100, .FRAME_SP64 = top}, frame;
	_Alignas(16) unsigned char fp[512] = {0};

#ifndef TEST_AS_AARCH64
	start.cs = 0x33; start.rflags = 0x602;
#endif
	capture_native64 = 1;
	process->started = 1;
	/* Refused actions change nothing. */
	*wire = (struct UNIX_SIGACTION64) {.handler = 0x401100, .restorer = 0x401200};
	assert(signal64_action(0, NULL, NULL) == -22 && signal64_action(32, NULL, NULL) == -22);
	assert(signal64_action(UNIX64_SIGKILL, NULL, NULL) == -22);
	assert(signal64_action(UNIX64_SIGSTOP, (void *) user, NULL) == -22);
	assert(signal64_action(UNIX64_SIGINT, (void *) 8, NULL) == -14);
	assert(signal64_action(UNIX64_SIGINT, (void *) user, (void *) 8) == -14);
	wire->flags = 4;
	assert(signal64_action(UNIX64_SIGINT, (void *) user, NULL) == -22);
	*wire = (struct UNIX_SIGACTION64) {.handler = user, .restorer = 0x401200};
	assert(signal64_action(UNIX64_SIGINT, (void *) user, NULL) == -14);
	*wire = (struct UNIX_SIGACTION64) {.handler = 0x401100};
	assert(signal64_action(UNIX64_SIGINT, (void *) user, NULL) == -14);
	assert(process->signals.actions[UNIX64_SIGINT - 1].handler == UNIX64_SIG_DFL);
	act64(process, UNIX64_SIGINT, 0x401100, ~0U, UNIX64_SA_RESTART);
	assert(signal64_action(UNIX64_SIGINT, NULL, (void *) user) == 0);
	assert(wire->handler == 0x401100 && wire->flags == UNIX64_SA_RESTART);
	assert(wire->mask == (~0U >> 1 & ~(BITS64(KILL) | BITS64(STOP))));

	assert(signal64_mask(3, 0) == -22);
	assert(signal64_mask(UNIX64_SIG_SETMASK, ~0ULL) == 0);
	assert(signal64_mask(UNIX64_SIG_UNBLOCK, ~BITS64(HUP)) == wire->mask);
	assert(signal64_mask(UNIX64_SIG_BLOCK, BITS64(TERM)) == BITS64(HUP));
	assert(signal64_mask(UNIX64_SIG_SETMASK, 0) == (BITS64(HUP) | BITS64(TERM)));

	/* An interrupted read runs again only after a SA_RESTART handler. */
	for (int again = 0; again < 2; again++) {
		act64(process, UNIX64_SIGINT, 0x401100, 0, again ? UNIX64_SA_RESTART : 0);
		signal64_send(process, UNIX64_SIGINT);
		signal64_interrupted(UNIX64_SYS_READ, 7);
		frame = start; frame.FRAME_RESULT64 = (uint64_t) -4;
		assert(deliver64(&frame, fp) == 0 && frame.FRAME_ARG64 == UNIX64_SIGINT);
		assert(signals->depth == 1 && signals->blocked == BITS64(INT));
		assert(frame.FRAME_SP64 < top && process->signals.pending == 0);
#ifndef TEST_AS_AARCH64
		assert(!(frame.rflags & 0x400));
#endif
		frame.FRAME_SP64 = signals->frames[0].return_sp;
		assert(process64_signal_user64(UNIX64_SYS_SIGNAL_RETURN, &frame, fp) == 0);
		assert(frame.FRAME_SP64 == top && signals->blocked == 0 && signals->depth == 0);
		assert(frame.FRAME_PC64 == 0x401100 - (again ? SYSCALL_SIZE64 : 0));
#ifdef TEST_AS_AARCH64
		assert(frame.x[0] == (again ? 7 : (uint64_t) -4));
#else
		assert(frame.rax == (again ? UNIX64_SYS_READ : (uint64_t) -4));
#endif
	}
	/* Without a handler the call never ended; a timed wait still fails. */
	signal64_interrupted(UNIX64_SYS_WAITPID, 9);
	frame = start;
	assert(deliver64(&frame, fp) == 0 && frame.FRAME_PC64 == 0x401100 - SYSCALL_SIZE64);
	signal64_interrupted(UNIX64_SYS_FUTEX_WAIT, 9);
	frame = start;
	assert(deliver64(&frame, fp) == 0 && frame.FRAME_PC64 == 0x401100);

	/* Two at once nest; each return restores what it interrupted. */
	act64(process, UNIX64_SIGHUP, 0x401100, BITS64(TERM), UNIX64_SA_RESETHAND);
	act64(process, UNIX64_SIGTERM, 0x401100, 0, 0);
	act64(process, UNIX64_SIGUSR1, 0x401100, 0, UNIX64_SA_NODEFER);
	signal64_send(process, UNIX64_SIGHUP);
	signal64_send(process, UNIX64_SIGTERM);
	signal64_send(process, UNIX64_SIGUSR1);
	frame = start;
	assert(deliver64(&frame, fp) == 0 && signals->depth == 2);
	assert(process->signals.pending == BITS64(TERM) && frame.FRAME_ARG64 == UNIX64_SIGUSR1);
	assert(signals->blocked == (BITS64(HUP) | BITS64(TERM)));
	assert(process->signals.actions[0].handler == UNIX64_SIG_DFL);
	/* longjmp out of both: the stack is above them, so they are gone. */
	assert(signal64_mask(UNIX64_SIG_SETMASK, 0) != 0);
	frame = start;
	assert(deliver64(&frame, fp) == 0 && signals->depth == 1 && process->signals.pending == 0);
	/* Exactly at the return address the handler is still returning. */
	frame.FRAME_SP64 = signals->frames[0].return_sp;
	assert(deliver64(&frame, fp) == 0 && signals->depth == 1);
	assert(process64_signal_user64(UNIX64_SYS_SIGNAL_RETURN, &frame, fp) == 0);
	assert(signals->depth == 0 && signals->blocked == 0);
	/* Out of frames: handlers wait and do not interrupt; SIGKILL does. */
	frame = start;
	for (int i = 0; i < SIGNAL_FRAMES64 + 1; i++) {
		signal64_send(process, UNIX64_SIGUSR1);
		assert(deliver64(&frame, fp) == 0);
	}
	assert(signals->depth == SIGNAL_FRAMES64 && process->signals.pending == BITS64(USR1));
	assert(!process64_signal_pending64(&process->thread));
	assert(process64_signal_user64(UNIX64_SYS_SIGNAL_RAISE, &frame, fp) == -16);
	signals->depth = 0; process->signals.pending = 0;

	alarms64(process, (void *) wire, (void *) user);
	frame = start;
	struck64(process, &frame, fp);
	/* SIGSUSPEND's mask lasts until the handler that ends it returns. */
	act64(process, UNIX64_SIGTERM, 0x401100, 0, UNIX64_SA_RESTART);
	signals->blocked = BITS64(TERM);
	signal64_send(process, UNIX64_SIGTERM);
	assert(!process64_signal_pending64(&process->thread));
	assert(signal64_suspend(BITS64(INT)) == -4 && signals->blocked == BITS64(INT));
	signal64_interrupted(UNIX64_SYS_SIGSUSPEND, BITS64(INT));
	frame = start;
	assert(deliver64(&frame, fp) == 0 && signals->blocked == (BITS64(INT) | BITS64(TERM)));
	frame.FRAME_SP64 = signals->frames[0].return_sp;
	assert(process64_signal_user64(UNIX64_SYS_SIGNAL_RETURN, &frame, fp) == 0);
	assert(signals->blocked == BITS64(TERM) && frame.FRAME_PC64 == 0x401100);
	/* POLL's mask likewise, and it is not restarted after a handler... */
	signal64_send(process, UNIX64_SIGTERM);
	signal64_mask_begin64(0);
	signal64_interrupted(UNIX64_SYS_POLL, 0);
	signals->poll_again = 1;
	frame = start; frame.FRAME_RESULT64 = (uint64_t) -4;
	assert(deliver64(&frame, fp) == 0 && signals->depth == 1 && !signals->poll_again);
	frame.FRAME_SP64 = signals->frames[0].return_sp;
	assert(process64_signal_user64(UNIX64_SYS_SIGNAL_RETURN, &frame, fp) == 0);
	assert(signals->blocked == BITS64(TERM) && frame.FRAME_PC64 == start.FRAME_PC64);
	assert(frame.FRAME_RESULT64 == (uint64_t) -4);
	/* ...but goes on, with its own start, when none ran. */
	signal64_mask_begin64(0);
	signal64_interrupted(UNIX64_SYS_POLL, 0);
	frame = start;
	assert(deliver64(&frame, fp) == 0 && signals->poll_again && !signals->suspended);
	assert(signals->blocked == BITS64(TERM) && frame.FRAME_PC64 != start.FRAME_PC64);
	signals->poll_again = 0;
	signals->blocked = 0;

	/* A fault is handled once; blocked, ignored or default it is fatal. */
	act64(process, UNIX64_SIGSEGV, 0x401100, 0, 0);
	assert(signal64_fault(139, UNIX64_SIGSEGV) == 0 && !process->exited);
	frame = start;
	assert(deliver64(&frame, fp) == 0 && frame.FRAME_ARG64 == UNIX64_SIGSEGV);
	assert(signal64_fault(142, UNIX64_SIGSEGV) == 1 && process->wait_status == 11);
	assert(process->exit_status == 142);
	process->exited = 0; signals->depth = 0; signals->blocked = 0;
	assert(signal64_fault(134, UNIX64_SIGILL) == 1 && process->wait_status == 4);
	process->exited = 0;

	/* No stack for the handler, then the default action. */
	frame = start; frame.FRAME_SP64 = process->memory->stack.base;
	signal64_send(process, UNIX64_SIGTERM);
	assert(deliver64(&frame, fp) == 1 && process->wait_status == 11);
	process->exited = 0;
	signal64_send(process, UNIX64_SIGHUP);
	signal64_send(process, UNIX64_SIGKILL);
	frame = start;
	assert(deliver64(&frame, fp) == 1 && process->wait_status == 9);
	assert(process->exit_status == 137);
	process->exited = 0; process->signals.pending = 0;

	/* exec keeps masks and ignored signals, never handlers. */
	act64(process, UNIX64_SIGINT, UNIX64_SIG_IGN, 0, 0);
	signals->blocked = BITS64(USR1);
	signal64_send(process, UNIX64_SIGUSR1);
	/* Nor a call cut short, which would restart in the new program. */
	signals->restart_number = UNIX64_SYS_READ; signals->poll_again = 1;
	signal64_exec(process);
	assert(signals->restart_number == 0 && !signals->poll_again);
	assert(process->signals.actions[UNIX64_SIGINT - 1].handler == UNIX64_SIG_IGN);
	assert(process->signals.actions[UNIX64_SIGTERM - 1].handler == UNIX64_SIG_DFL);
	assert(process->signals.ignored == (DEFAULT_IGNORED64 | BITS64(INT)));
	assert(signals->blocked == BITS64(USR1) && process->signals.pending == BITS64(USR1));
	signal64_init(process);
	process->started = 0; capture_native64 = 0;
}

#endif
