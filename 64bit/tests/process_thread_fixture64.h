#ifndef MOWKOW64_PROCESS_THREAD_FIXTURE64_H
#define MOWKOW64_PROCESS_THREAD_FIXTURE64_H

#include <setjmp.h>

/* The runner never returns; its final sleep ends the fixture's visit. */
static jmp_buf parked64;
static void (*thread_body64)(struct PROCESS_THREAD64 *thread);
static struct PROCESS_THREAD64 *thread_seen64;

int task_sleep64(struct TASK64 *task)
{
	assert(irq_off64 && task == current_task64 && task->process == NULL);
	longjmp(parked64, 1);
}

int platform_user_resume64(const struct USER_CONTEXT64 *context, uintptr_t *runner)
{
	struct PROCESS_THREAD64 *thread = process64_current_thread();

	assert(irq_off64 && context == &thread->fork_context && runner == &thread->saved_kernel_rsp);
	assert(process64_entry_stack_top() == entry_top64 && tls_pointer64 == context->tls);
	thread_seen64 = thread;
	if (thread_body64 != NULL) {
		irq_off64 = 0;
		thread_body64(thread);
		irq_off64 = 1;
	}
	return 0;
}

static struct PROCESS_THREAD64 *thread_by_id64(int64_t tid)
{
	for (size_t i = 0; i < THREAD64_SLOTS; i++) {
		struct PROCESS_THREAD64 *thread = process64_thread_slot64(i);

		if (thread != NULL && thread->tid == tid) { return thread; }
	}
	return NULL;
}

static void run_thread64(struct PROCESS_THREAD64 *thread, void (*body)(struct PROCESS_THREAD64 *))
{
	struct TASK64 *saved = current_task64;
	struct PROCESS64 *process = thread->process;
	unsigned int count = process->thread_count;

	thread_body64 = body; thread_seen64 = NULL;
	current_task64 = thread->runner;
	if (setjmp(parked64) == 0) { runner64(); }
	assert(irq_off64 && active_space64 == &kernel_space64 && tls_pointer64 == 0);
	assert(thread->state == THREAD_DEAD64 && process->thread_count == count - 1);
	current_task64 = saved;
	process64_switch_task64(saved);
	irq_off64 = 0;
}

static uintptr_t flag64;
static void thread_leaves64(struct PROCESS_THREAD64 *thread)
{
	struct PROCESS_THREAD64 *first = &thread->process->thread;
	void *buffer = process64_io_buffer(10);

	assert(buffer != NULL && thread->io_storage.size == 4096);
	assert(process64_current() == thread->process && !process64_ending64(thread));
	assert((void *) thread->io_storage.kernel_address == buffer && first->io_storage.size == 0);
	futex_woken64 = 0;
	process64_thread_exit64(flag64);
	assert(futex_woken64 == flag64 && *(int32_t *) thread->process->memory->heap_backing == 1);
	/* Leaving is the thread's own affair. */
	assert(process64_return_to_user64(1) == 1 && !process64_ending64(first));
	assert(!thread->process->exited);
}

static void thread_exits_process64(struct PROCESS_THREAD64 *thread)
{
	int wakes = waiter_wakes64;

	process64_exit_current(9);
	/* All three threads have to notice, and only the first status counts. */
	assert(waiter_wakes64 == wakes + 3 && process64_ending64(&thread->process->thread));
	process64_terminate_current(130, 2);
	assert(thread->process->wait_status == 9 << 8 && thread->process->exit_status == 9);
}

static int64_t start_thread64(struct PROCESS64 *process)
{
	struct NATIVE_FRAME64 frame = {0};
	unsigned char fp[512] = {0};
	uintptr_t heap = process->memory->heap.base;

	return process64_thread_user64(&frame, fp, 0x401100, heap + 4096, heap + 64, 7);
}

/* The other threads leave a stop only with the process. */
static void stop_ends64(struct PROCESS64 *process)
{
	assert(process->stopped);
	signal64_send(process, UNIX64_SIGCONT);
	assert(!process->stopped);
}

static void thread_signals64(struct PROCESS64 *process, struct PROCESS_THREAD64 *thread)
{
	struct PROCESS_THREAD64 *first = &process->thread;
	struct TASK64 task = {.process = process, .thread = thread};
	struct NATIVE_FRAME64 frame = {0};
	int wakes;

#ifndef TEST_AS_AARCH64
	frame.cs = 0x33;
#endif
	process->started = 1;
	thread->task = &task;
	/* A signal for the process goes to whoever does not block it. */
	first->signals.blocked = BITS64(TERM) | BITS64(USR1);
	wakes = waiter_wakes64;
	signal64_send(process, UNIX64_SIGTERM);
	assert(waiter_wakes64 == wakes + 1 && process->signals.pending == BITS64(TERM));
	assert(process64_interrupted64(thread) && !process64_interrupted64(first));
	assert(signal64_pending() == BITS64(TERM));
	process->signals.pending = 0;
	/* One for a thread stays with it, also when that thread blocks it. */
	assert(signal64_kill_thread(first->tid, UNIX64_SIGUSR1) == 0);
	assert(first->signals.pending == BITS64(USR1) && process->signals.pending == 0);
	assert(!process64_signal_pending64(first) && !process64_signal_pending64(thread));
	first->signals.pending = 0;
	assert(signal64_kill_thread(thread->tid, UNIX64_SIGUSR1) == 0);
	assert(process64_signal_pending64(thread) && !process64_signal_pending64(first));
	assert(signal64_kill_thread(1, UNIX64_SIGUSR1) == -3);
	assert(signal64_kill_thread(0, UNIX64_SIGUSR1) == -22);
	assert(signal64_kill_thread(thread->tid, 33) == -22);
	assert(signal64_kill_thread(thread->tid, 32) == -22);
	/* The sibling's return to user mode leaves it alone. */
	assert(process64_native_return64(&frame, NULL) == 0);
	assert(thread->signals.pending == BITS64(USR1));
	/* Ignoring a signal discards it wherever it waits. */
	thread->signals.pending |= BITS64(CHLD);
	update_ignored64(process);
	assert(thread->signals.pending == BITS64(USR1));
	thread->signals.pending = 0;
	/* A stop holds every thread until the process continues. */
	first->signals.blocked = 0;
	thread->signals.blocked = BITS64(STOP);
	current_task64 = &task;
	process->stopped = 1;
	stop_sleep64 = stop_ends64;
	irq_off64 = 1; assert(process64_native_return64(&frame, NULL) == 0); irq_off64 = 0;
	stop_sleep64 = NULL;
	assert(!process->stopped);
	process->job_status = 0;
	thread->signals.blocked = 0;
	thread->task = NULL;
	process->started = 0;
}

static void threads64(void)
{
	struct PROCESS64 *process = NULL;
	struct PROCESS_THREAD64 *thread;
	struct TASK64 task = {0};
	size_t empty = live_pages64, base;
	unsigned int allocations;
	int64_t tid, more[4];

	fixture64(); assert(prepare64(&process) == 0);
	process->state = PROCESS_RUNNING64; process->thread.task = &task;
	task.process = process; current_task64 = &task;
	irq_off64 = 1; assert(address_space_activate64(process->memory->space) == 0); irq_off64 = 0;
	assert(start_thread64(process) == -38);
	unix_fixture64(); assert(exec_fixture64(process) == 0);
	assert(process->exec_thread == NULL && !process->exec_alone);
	base = live_pages64;
	flag64 = process->memory->heap.base;
	capture_native64 = 1;
	assert(process64_thread_user64(&task, NULL, 0x401100, flag64 + 4088, flag64, 0) == -22);
	assert(process64_thread_user64(&task, NULL, 0x401100, flag64 + 4096, flag64 + 8, 0) == -22);
	assert(process64_thread_user64(&task, NULL, 0x401100, flag64, flag64, 0) == -14);
	assert(process64_thread_user64(&task, NULL, flag64, flag64 + 4096, flag64, 0) == -14);
	assert(process64_thread_user64(&task, NULL, 0x401100, flag64 + 4096, 0x401000, 0) == -14);
	assert(live_pages64 == base && process->thread_count == 0);

	allocations = alloc_calls64;
	process->thread.signals.blocked = BITS64(HUP);
	tid = start_thread64(process);
	allocations = alloc_calls64 - allocations;
	thread = thread_by_id64(tid);
	assert(tid > 1 && tid != process->pid && thread != NULL && thread->process == process);
	assert(process->thread_count == 1 && thread->signals.blocked == BITS64(HUP));
	const struct NATIVE_FRAME64 *start = (void *) thread->fork_context.frame;

	assert(start->FRAME_PC64 == 0x401100 && start->FRAME_ARG64 == 7);
	assert(thread->fork_context.tls == flag64 + 64);
	assert(start->FRAME_SP64 == flag64 + 4096 - (SYSCALL_SIZE64 == 2 ? 8 : 0));
	assert(process64_thread_slot64(THREAD64_SLOTS) == NULL && pid_taken64((uint32_t) tid));
	process->thread.signals.blocked = thread->signals.blocked = 0;
	thread_signals64(process, thread);
	current_task64 = &task;
	run_thread64(thread, thread_leaves64);
	assert(thread_seen64 == thread && !process->exited);
	assert(thread_by_id64(tid) == NULL && live_pages64 > base);
	/* A failed free leaves it for the next collection. */
	free_fail64 = (int) free_calls64; free_persistent64 = 1;
	process64_collect(); assert(thread->state == THREAD_DEAD64);
	free_fail64 = -1; free_persistent64 = 0;
	process64_collect();
	assert(thread->state == THREAD_FREE64 && live_pages64 == base);

	for (unsigned int i = 0; i < allocations; i++) {
		alloc_fail64 = (int) (alloc_calls64 + i);
		assert(start_thread64(process) == -12);
		alloc_fail64 = -1;
		assert(process->thread_count == 0 && live_pages64 == base);
	}
	process->thread_count = PROCESS64_THREADS - 1;
	assert(start_thread64(process) == -11);
	process->thread_count = 0;
	/* The fixture has four tasks. */
	for (int i = 0; i < 4; i++) { more[i] = start_thread64(process); assert(more[i] > 0); }
	assert(start_thread64(process) == -11 && process->thread_count == 4);

	/* Exec by a further thread is the first one's to finish. */
	thread = thread_by_id64(more[0]);
	process->exec_thread = thread; process->exec_alone = 1;
	assert(process64_ending64(&process->thread) && !process64_ending64(thread));
	assert(process64_interrupted64(thread_by_id64(more[1])));
	run_thread64(thread_by_id64(more[1]), thread_leaves64);
	assert(thread_seen64 == NULL);
	process->exec_thread = NULL; process->exec_alone = 0;
	thread->task = thread->runner;
	run_thread64(thread_by_id64(more[2]), thread_exits_process64);
	/* No thread starts user code once the process is over. */
	run_thread64(thread_by_id64(more[3]), thread_exits_process64);
	assert(thread_seen64 == NULL);
	thread->task = NULL;
	run_thread64(thread, NULL);
	assert(process->thread_count == 0);
	process64_collect(); assert(live_pages64 == base);
	irq_off64 = 1; assert(address_space_activate64(NULL) == 0); irq_off64 = 0;
	task.process = NULL; process->thread.task = NULL; process->state = PROCESS_READY64;
	process->started = 0;
	assert(process64_discard_prepared(&process) == 0 && live_pages64 == empty);
	capture_native64 = 0;
	current_task64 = NULL;
}

#endif
