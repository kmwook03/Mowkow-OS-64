/*
 * process64.c -- 유저 프로세스
 *
 * ELF64를 올리고, 스택과 힙을 붙이고, 링 3으로 들어갔다가 돌아오는 자리다.
 * 열린 파일 표도 프로세스마다 하나씩 갖고 있다.
 *
 * Each process owns private user backing, page tables and an entry stack.
 * Legacy launch resumes on its runner stack before detaching/reclaiming.
 * UNIX exec keeps that continuation and replaces only the user image bank.
 */
#include <asmfunc64.h>
#include <arch/platform64.h>
#include <console64.h>
#include <file_map64.h>
#include <dsctbl64.h>
#include <elf64_loader.h>
#include <kstring64.h>
#include <memory64.h>
#include <mtask64.h>
#include <process64.h>
#include <process_file64.h>
#include <tty64.h>
#include <uapi/unix64.h>
#include <unix_wait64.h>
#include <user_access64.h>
#include <stddef.h>
#include <stdint.h>

/*
 * 실측으로 정한 값. report_usage가 프로세스마다 COM1에 실제 사용량을 찍는다.
 *
 * 힙: 나노의 사용량은 파일 크기가 아니라 줄 수를 따라간다 - 줄마다 최소
 * 64바이트다. 8 KiB짜리 4000줄 파일이 256 KiB의 98.5%를 먹었다. 1 MiB면
 * 같은 파일이 25% 언저리고, 64 KiB(MAX_FILE) 소스 파일도 편집할 여유가 남는다.
 * 스택: 나노가 472바이트, 다른 앱은 그보다 적게 썼다. 64 KiB는 135배 여유라
 * 사용자 스택 범위와 가드 페이지는 user_layout64.h에서 정의한다.
 */
#define USER_STACK_ALIGNMENT64 16U

struct PROCESS64_ARGS {
	char line[PROCESS64_CMDLINE_MAX];
	size_t offsets[PROCESS64_MAX_ARGS];
	size_t lengths[PROCESS64_MAX_ARGS];
	size_t argc;
};

/* PID 1 is a permanent kernel reaper, not a user init image. */
static struct PROCESS64 init_process64 = {
	.state = PROCESS_RUNNING64, .pid = 1
};
static struct PROCESS64 process_table[PROCESS64_MAX - 1];
static struct PROCESS_THREAD64 thread_pool64[THREAD64_POOL];
static uint32_t next_pid = 2;

static void memzero(void *ptr, size_t size)
{
	uint8_t *p;

	p = (uint8_t *) ptr;
	while (size-- > 0) {
		*p++ = 0;
	}
}

static void copy_bytes(void *dst, const void *src, size_t size)
{
	uint8_t *d;
	const uint8_t *s;

	d = (uint8_t *) dst;
	s = (const uint8_t *) src;
	while (size-- > 0) {
		*d++ = *s++;
	}
}

/* Registry fields are protected by short IRQ-save transactions. Allocation,
 * address-space teardown, I/O and sleeping always happen outside this guard.
 */
static int process_owned64(const struct PROCESS64 *process)
{
	for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
		if (process == &process_table[i]) { return 1; }
	}
	return 0;
}

struct PROCESS64 *process64_slot64(size_t index)
{
	return index < PROCESS64_MAX - 1 && process_table[index].state != PROCESS_FREE64 ?
		&process_table[index] : NULL;
}

struct PROCESS_THREAD64 *process64_thread_slot64(size_t index)
{
	struct PROCESS_THREAD64 *thread;

	if (index < PROCESS64_MAX - 1) {
		return process_table[index].state != PROCESS_FREE64 ?
			&process_table[index].thread : NULL;
	}
	if (index >= THREAD64_SLOTS) { return NULL; }
	thread = &thread_pool64[index - (PROCESS64_MAX - 1)];
	return thread->state == THREAD_LIVE64 ? thread : NULL;
}

/* A group or session outlives the process it is named after. */
static int pid_taken64(uint32_t pid)
{
	for (size_t i = 0; i < THREAD64_POOL; i++) {
		if (thread_pool64[i].state != THREAD_FREE64 && thread_pool64[i].tid == pid) {
			return 1;
		}
	}
	for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
		const struct PROCESS64 *process = &process_table[i];

		if (process->state != PROCESS_FREE64 && (process->pid == pid ||
			process->pgid == pid || process->sid == pid)) { return 1; }
	}
	return 0;
}

/* An unused process or thread ID. Caller holds irq-save. */
static uint32_t take_pid64(void)
{
	/* Each process occupies at most three IDs, each thread one. */
	for (size_t attempt = 0; attempt <= 3 * PROCESS64_MAX + THREAD64_POOL; attempt++) {
		uint32_t pid = next_pid;

		if (pid < 2 || pid > PROCESS64_PID_MAX) { pid = 2; }
		next_pid = pid == PROCESS64_PID_MAX ? 2 : pid + 1;
		if (!pid_taken64(pid)) { return pid; }
	}
	return 0;
}

static struct PROCESS64 *process_by_pid64(uint32_t pid)
{
	if (pid == 1) { return &init_process64; }
	for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
		if (process_table[i].state != PROCESS_FREE64 && process_table[i].pid == pid) {
			return &process_table[i];
		}
	}
	return NULL;
}

int process64_reserve_child(struct PROCESS64 *parent, struct PROCESS64 **result)
{
	uint64_t irq;
	struct PROCESS64 *process = NULL;
	uint32_t pid;

	if (result == NULL || *result != NULL) { return -22; }
	if (parent == NULL) { parent = &init_process64; }
	irq = platform_irq_save64();
	if ((parent != &init_process64 && !process_owned64(parent)) ||
		(parent->state != PROCESS_RUNNING64 && parent->state != PROCESS_READY64) ||
		parent->exited) {
		platform_irq_restore64(irq);
		return -3;
	}
	for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
		if (process_table[i].state == PROCESS_FREE64) {
			process = &process_table[i];
			break;
		}
	}
	pid = process != NULL ? take_pid64() : 0;
	if (pid != 0) {
		memzero(process, sizeof(*process));
		process->memory = &process->images[0];
		process->pid = process->thread.tid = pid;
		process->thread.process = process;
		process->parent_pid = parent->pid;
		/* A program the kernel starts leads its own session. */
		process->pgid = parent == &init_process64 ? pid : parent->pgid;
		process->sid = parent == &init_process64 ? pid : parent->sid;
		process->umask = parent == &init_process64 ? 022 : parent->umask;
		signal64_init(process);
		process->state = PROCESS_LOADING64;
		*result = process;
	}
	platform_irq_restore64(irq);
	return pid != 0 ? 0 : -11;
}

static struct PROCESS64 *process_alloc(void)
{
	struct PROCESS64 *process = NULL;

	(void) process64_reserve_child(process64_current(), &process);
	return process;
}

static int range_contains64(const struct PROCESS64_RANGE *range, uintptr_t ptr, size_t size)
{
	size_t offset;

	if (range->base == 0 || range->size == 0 ||
		range->size > UINTPTR_MAX - range->base || ptr < range->base) {
		return 0;
	}
	offset = ptr - range->base;
	/* Do not merge adjacent image/stack/heap ranges, even for contiguous RAM.
	   A zero-byte buffer may point at this valid range's one-past-end address. */
	return offset <= range->size && size <= range->size - offset;
}

/* 실행 중인 프로세스는 태스크마다 다르다. 콘솔이 여러 개면 전역 하나로는
   서로의 saved_kernel_rsp를 덮어쓴다. */
struct PROCESS64 *process64_current(void)
{
	struct TASK64 *task = task_now64();

	return task != NULL ? task->process : NULL;
}

static struct PROCESS_THREAD64 *task_thread64(const struct TASK64 *task)
{
	if (task == NULL || task->process == NULL) { return NULL; }
	return task->thread != NULL ? task->thread : &task->process->thread;
}

struct PROCESS_THREAD64 *process64_current_thread(void)
{
	return task_thread64(task_now64());
}

static int process_user_access64(const void *ptr, size_t size, unsigned int access)
{
	static const struct PROCESS64_RANGE window = {
		.base = UNIX_MAP_BASE64, .size = UNIX_MAP_END64 - UNIX_MAP_BASE64
	};
	struct PROCESS64 *process = process64_current();
	uintptr_t p;

	if (process == NULL || ptr == NULL) {
		return 0;
	}
	p = (uintptr_t) ptr;
	if (size > UINTPTR_MAX - p) {
		return 0;
	}
	if (!range_contains64(&process->memory->image, p, size) &&
		!range_contains64(&process->memory->stack, p, size) &&
		!range_contains64(&process->memory->heap, p, size) &&
		!range_contains64(&window, p, size)) { return 0; }
	return size == 0 || address_space_validate64(process->memory->space, p, size, access) == 0;
}

int process64_user_range_valid(const void *ptr, size_t size)
{
	return process_user_access64(ptr, size, USER_READ64);
}

int process64_user_write_valid(void *ptr, size_t size)
{
	return process_user_access64(ptr, size, USER_WRITE64);
}

void *process64_io_buffer(size_t size)
{
	struct PROCESS_THREAD64 *thread = process64_current_thread();
	uintptr_t rounded;

	if (thread == NULL || size > USER_IMAGE_END64 - USER_IMAGE_BASE64) { return NULL; }
	if (size == 0) { return &thread->io_empty; }
	if (!thread->io_ready || size > thread->io_storage.size) {
		if (align_up_checked64(size, USER_PAGE_SIZE64, &rounded) != 0 ||
			user_backing_free64(&thread->io_storage) != 0) { return NULL; }
		thread->io_ready = 0;
		if (user_backing_alloc64(&thread->io_storage, rounded) != 0) { return NULL; }
		thread->io_ready = 1;
	}
	return (void *) thread->io_storage.kernel_address;
}

void process64_wake_threads64(const struct PROCESS64 *process)
{
	uint64_t irq = platform_irq_save64();

	for (size_t i = 0; i < THREAD64_SLOTS; i++) {
		struct PROCESS_THREAD64 *thread = process64_thread_slot64(i);

		if (thread != NULL && thread->process == process && thread->task != NULL) {
			(void) task_run64(thread->task, -1, 0);
		}
	}
	platform_irq_restore64(irq);
}

void process64_exit_current(int status)
{
	struct PROCESS64 *process = process64_current();

	uint64_t irq;

	if (process == NULL) {
		return;
	}
	irq = platform_irq_save64();
	/* The first thread to end the process decides how it ended. */
	if (!process->exited) {
		process->exited = 1;
		process->exit_status = status;
		process->wait_status = ((unsigned int) status & 0xffU) << 8;
		if (process->thread_count != 0) { process64_wake_threads64(process); }
	}
	platform_irq_restore64(irq);
}

void process64_terminate_current(int status, unsigned int signal)
{
	struct PROCESS64 *process = process64_current();
	uint64_t irq;

	if (process == NULL || signal == 0 || signal > 127) { return; }
	irq = platform_irq_save64();
	if (!process->exited) {
		process64_exit_current(status);
		process->wait_status = (int) signal;
	}
	platform_irq_restore64(irq);
}

int process64_ending64(const struct PROCESS_THREAD64 *thread)
{
	const struct PROCESS64 *process = thread->process;

	return thread->exited || process->exited ||
		(process->exec_alone && process->exec_thread != thread);
}

int process64_interrupted64(const struct PROCESS_THREAD64 *thread)
{
	return process64_ending64(thread) ||
		console64_close_requested(thread->process->console) ||
		process64_signal_pending64(thread);
}

int process64_return_to_user64(int user_mode)
{
	struct PROCESS64 *process = process64_current();

	if (!user_mode || process == NULL) { return 0; }
	if (!process->exited && console64_close_requested(process->console)) {
		process64_terminate_current(PROCESS64_EXIT_CLOSED, 15);
	}
	return process64_ending64(process64_current_thread());
}

uintptr_t process64_current_exit_rsp(void)
{
	struct PROCESS_THREAD64 *thread = process64_current_thread();

	return thread != NULL ? thread->saved_kernel_rsp : 0;
}

int process64_current_exit_status(void)
{
	struct PROCESS64 *process = process64_current();

	return process != NULL ? process->exit_status : -1;
}

static int copy_program_name64(const char *path, char *name, size_t capacity)
{
	size_t i;

	if (path == NULL || name == NULL || capacity == 0) {
		return PROCESS64_ERR_INVALID;
	}
	for (i = 0; i < capacity; i++) {
		if (path[i] == '\0' || path[i] == ' ') {
			name[i] = '\0';
			return i != 0 ? 0 : PROCESS64_ERR_INVALID;
		}
		if (i == capacity - 1) {
			return PROCESS64_ERR_ARGS;
		}
		name[i] = path[i];
	}
	return PROCESS64_ERR_ARGS;
}

static int parse_args64(const char *cmdline, struct PROCESS64_ARGS *args)
{
	size_t len;
	size_t pos;
	size_t start;

	if (cmdline == NULL || args == NULL) {
		return PROCESS64_ERR_INVALID;
	}
	/* Snapshot once so validation and stack construction use identical input. */
	if (str_copy64(args->line, sizeof(args->line), cmdline) != 0) {
		return PROCESS64_ERR_ARGS;
	}
	len = strlen(args->line);
	args->argc = 0;
	pos = 0;
	while (pos < len) {
		while (pos < len && args->line[pos] == ' ') {
			pos++;
		}
		if (pos == len) {
			break;
		}
		if (args->argc == PROCESS64_MAX_ARGS) {
			return PROCESS64_ERR_ARGS;
		}
		start = pos;
		while (pos < len && args->line[pos] != ' ') {
			pos++;
		}
		args->offsets[args->argc] = start;
		args->lengths[args->argc++] = pos - start;
		args->line[pos] = '\0';
		if (pos < len) {
			pos++;
		}
	}
	return 0;
}

/* Plan all byte ranges before writing; argv pointers refer to user addresses,
   while writes use the kernel backing alias on both architectures. */
static int setup_args64(struct PROCESS64 *process, const struct PROCESS64_ARGS *args,
	uintptr_t *rsp_out, uintptr_t *argv_out)
{
	uintptr_t base;
	uintptr_t backing;
	uintptr_t sp;
	uintptr_t argv[PROCESS64_MAX_ARGS];
	uintptr_t *user_argv;
	size_t size;
	size_t bytes;
	size_t i;

	if (process == NULL || args == NULL || rsp_out == NULL || argv_out == NULL ||
		args->argc > PROCESS64_MAX_ARGS) {
		return PROCESS64_ERR_INVALID;
	}
	base = process->memory->stack.base;
	size = process->memory->stack.size;
	backing = process->memory->stack_backing != 0 ? process->memory->stack_backing : base;
	if (base == 0 || backing == 0 || size == 0 ||
		size > UINTPTR_MAX - base || size > UINTPTR_MAX - backing ||
		(base & (USER_STACK_ALIGNMENT64 - 1)) != 0 ||
		(backing & (USER_STACK_ALIGNMENT64 - 1)) != 0 ||
		(size & (USER_STACK_ALIGNMENT64 - 1)) != 0) {
		return PROCESS64_ERR_STACK;
	}
	sp = base + size;
	for (i = 0; i < args->argc; i++) {
		if (args->offsets[i] >= sizeof(args->line) ||
			args->lengths[i] >= sizeof(args->line) - args->offsets[i] ||
			args->line[args->offsets[i] + args->lengths[i]] != '\0') {
			return PROCESS64_ERR_INVALID;
		}
		if (args->lengths[i] >= sp - base) {
			return PROCESS64_ERR_STACK;
		}
		sp -= args->lengths[i] + 1;
		argv[i] = sp;
	}
	/* argc is bounded by MAX_ARGS before the terminator and byte count. */
	bytes = (args->argc + 1) * sizeof(uintptr_t);
	if (bytes > sp - base) {
		return PROCESS64_ERR_STACK;
	}
	/* Fixed 16-byte ABI alignment rounds down without addition overflow. */
	sp = (sp - bytes) & ~(uintptr_t) (USER_STACK_ALIGNMENT64 - 1);
	/* Leave one aligned slot below argv for the CRT's first call frame. */
	if (sp < base || sp - base < USER_STACK_ALIGNMENT64) {
		return PROCESS64_ERR_STACK;
	}
	for (i = 0; i < args->argc; i++) {
		copy_bytes((void *) (backing + (argv[i] - base)),
			args->line + args->offsets[i], args->lengths[i] + 1);
	}
	user_argv = (uintptr_t *) (backing + (sp - base));
	for (i = 0; i < args->argc; i++) {
		user_argv[i] = argv[i];
	}
	user_argv[args->argc] = 0;
	*rsp_out = sp;
	*argv_out = sp;
	return 0;
}

static int runtime_ready64;

void process64_switch_task64(const struct TASK64 *task)
{
	const struct PROCESS64 *process = task != NULL ? task->process : NULL;
	const struct PROCESS_THREAD64 *thread = task_thread64(task);

	/* Before the first prepared execution, boot still owns its legacy root. */
	if (!runtime_ready64) { return; }
	if (address_space_activate64(process != NULL ? process->memory->space : NULL) != 0) {
		/* A bad scheduler/root invariant must not resume under another root. */
		__builtin_trap();
	}
	platform_process_stack64(thread != NULL ? thread->entry_storage.kernel_address +
		thread->entry_storage.size : 0);
}

uintptr_t process64_entry_stack_top(void)
{
	struct PROCESS64 *process = process64_current();
	struct PROCESS_THREAD64 *thread = process64_current_thread();

	if (process == NULL || process->state != PROCESS_RUNNING64 ||
		thread->entry_storage.size != PROCESS64_ENTRY_STACK_SIZE) { __builtin_trap(); }
	return thread->entry_storage.kernel_address + thread->entry_storage.size;
}

/* No resource work under the registry guard. A failed free retains the owner
 * in REAP; only fully released processes may publish a waitable zombie.
 */
int process64_release_image(struct PROCESS_IMAGE64 *image)
{
	int status = address_space_destroy64(&image->space);

	if (status != 0) { return status; }
	status = user_backing_free64(&image->heap_storage);
	if (status == 0) { status = user_backing_free64(&image->stack_storage); }
	if (status == 0) { status = user_backing_free64(&image->image_storage); }
	if (status == 0) { status = user_backing_free64(&image->elf_snapshot); }
	file_map_reclaim64();
	if (status == 0) { memzero(image, sizeof(*image)); }
	return status;
}

/* A thread that runs no more. Its task, if it has its own, is parked. */
static int thread_release64(struct PROCESS_THREAD64 *thread)
{
	int status;

	if (thread->runner != NULL) {
		status = task_kill64(thread->runner);
		if (status != 0) { return status; }
		thread->runner = NULL;
	}
	status = user_backing_free64(&thread->runner_storage);
	if (status == 0) { status = user_backing_free64(&thread->io_storage); }
	if (status == 0) { status = user_backing_free64(&thread->entry_storage); }
	return status;
}

/* Free what parked threads left. A failed free is tried again next time. */
static void collect_threads64(void)
{
	for (size_t i = 0; i < THREAD64_POOL; i++) {
		struct PROCESS_THREAD64 *thread = &thread_pool64[i];
		uint64_t irq = platform_irq_save64();
		int claimed = thread->state == THREAD_DEAD64;

		if (claimed) { thread->state = THREAD_REAP64; }
		platform_irq_restore64(irq);
		if (!claimed) { continue; }
		claimed = thread_release64(thread) == 0;
		irq = platform_irq_save64();
		if (claimed) { memzero(thread, sizeof(*thread)); }
		else { thread->state = THREAD_DEAD64; }
		platform_irq_restore64(irq);
	}
}

static int process_release64(struct PROCESS64 *process)
{
	int status = thread_release64(&process->thread);

	if (status != 0) { return status; }
	process_files_close64(process, 0);
	status = address_space_destroy64(&process->images[0].space);

	if (status == 0) { status = address_space_destroy64(&process->images[1].space); }
	if (status != 0) { return status; }
	status = user_backing_free64(&process->exec_storage);
	if (status == 0) { status = process64_release_image(&process->images[0]); }
	if (status == 0) { status = process64_release_image(&process->images[1]); }
	return status;
}

static void process_reparent64(const struct PROCESS64 *parent)
{
	for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
		struct PROCESS64 *child = &process_table[i];

		if (child->state != PROCESS_FREE64 && child->parent_pid == parent->pid) {
			child->parent_pid = 1;
			child->orphan = 1;
		}
	}
}

void process64_wake_parent64(struct PROCESS64 *parent)
{
	uint64_t irq = platform_irq_save64();

	/* No queue lock is held. Keep preemption disabled through admission: a
	 * close wake could otherwise let the waiter return and recycle its task
	 * between taking this pointer and task_run. The scheduler never sleeps
	 * here; failed admission is retried by collect.
	 */
	if (parent->waiter != NULL) { (void) task_run64(parent->waiter, -1, 0); }
	process64_wake_on64(&parent->waiter);
	platform_irq_restore64(irq);
}

static void process_wake_parent64(uint32_t pid)
{
	uint64_t irq = platform_irq_save64();
	struct PROCESS64 *parent = process_by_pid64(pid);

	if (parent != NULL) { process64_wake_parent64(parent); }
	platform_irq_restore64(irq);
}

static int process_finish64(struct PROCESS64 *process)
{
	int status = process_release64(process);
	struct PROCESS64 *parent;
	uint64_t irq;
	uint32_t parent_pid;

	if (status != 0) { return status; }
	irq = platform_irq_save64();
	process->console = NULL;
	process->state = PROCESS_ZOMBIE64;
	parent_pid = process->parent_pid;
	parent = process_by_pid64(parent_pid);
	if (parent != NULL && parent != &init_process64) {
		const struct SIGNAL_ACTION64 *action = &parent->signals.actions[UNIX64_SIGCHLD - 1];

		/* Such a parent never waits: leave the zombie to init. */
		if (action->handler == UNIX64_SIG_IGN || (action->flags & UNIX64_SA_NOCLDWAIT)) {
			process->parent_pid = 1;
			process->orphan = 1;
		}
		signal64_send(parent, UNIX64_SIGCHLD);
	}
	platform_irq_restore64(irq);
	process_wake_parent64(parent_pid);
	return 0;
}

void process64_collect(void)
{
	collect_threads64();
	for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
		struct PROCESS64 *process = &process_table[i];
		uint64_t irq = platform_irq_save64();
		int claimed = process->reap_pending;

		process->reap_pending = 0;
		platform_irq_restore64(irq);
		if (claimed) {
			int status = process->started ? process_finish64(process) :
				process64_discard_prepared(&process);

			if (status != 0) {
				irq = platform_irq_save64();
				process->reap_pending = 1;
				platform_irq_restore64(irq);
			}
		}
		/* Do not retain a raw pointer across wake/scheduling after a record
		 * becomes waitable: wait may already have consumed and reused it.
		 */
		irq = platform_irq_save64();
		process = &process_table[i];
		uint32_t parent_pid = process->state == PROCESS_ZOMBIE64 ?
			process->parent_pid : 0;

		if (parent_pid == 1 && (process->orphan || process->auto_reap)) {
			memzero(process, sizeof(*process));
			parent_pid = 0;
		}
		platform_irq_restore64(irq);
		if (parent_pid != 0) { process_wake_parent64(parent_pid); }
	}
}

int process64_console_busy64(const struct CONSOLE64 *console)
{
	uint64_t irq = platform_irq_save64();
	int busy = 0;

	for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
		if (process_table[i].state != PROCESS_FREE64 &&
			process_table[i].state != PROCESS_ZOMBIE64 &&
			process_table[i].console == console) { busy = 1; break; }
	}
	platform_irq_restore64(irq);
	return busy;
}

int process64_reap_console64(const struct CONSOLE64 *console)
{
	if (console == NULL) { return -22; }
	process64_collect();
	return process64_console_busy64(console) ? -16 : 0;
}

int process64_wait_child(struct PROCESS64 *parent, int32_t pid,
	unsigned int options, int32_t *reaped_pid, int32_t *wait_status)
{
	struct TASK64 *task = task_now64();

	if (reaped_pid == NULL || wait_status == NULL ||
		(options & ~(PROCESS64_WAIT_NOHANG | PROCESS64_WAIT_UNTRACED |
		PROCESS64_WAIT_CONTINUED)) != 0) {
		return -22;
	}
	if (parent == NULL) { parent = &init_process64; }
	for (;;) {
		uint64_t irq = platform_irq_save64();
		int children = 0;
		int status;

		if ((parent != &init_process64 && !process_owned64(parent)) ||
			(parent->state != PROCESS_READY64 && parent->state != PROCESS_RUNNING64) ||
			parent->exited || (parent != &init_process64 &&
			parent->state == PROCESS_RUNNING64 && parent != process64_current())) {
			platform_irq_restore64(irq);
			return -3;
		}
		if (parent->waiter != NULL && parent->waiter != task) {
			platform_irq_restore64(irq);
			return -16;
		}
		for (size_t i = 0; i < PROCESS64_MAX - 1; i++) {
			struct PROCESS64 *child = &process_table[i];

			if (child->state == PROCESS_FREE64 || !child->started || child->console_owner ||
				child->parent_pid != parent->pid ||
				(pid > 0 && child->pid != (uint32_t) pid) ||
				(pid == 0 && child->pgid != parent->pgid) ||
				(pid < -1 && child->pgid != -(uint32_t) pid)) { continue; }
			children = 1;
			if (child->job_status != 0 && child->state != PROCESS_ZOMBIE64 &&
				(options & (child->job_status == UNIX64_WAIT_CONTINUED_STATUS ?
				PROCESS64_WAIT_CONTINUED : PROCESS64_WAIT_UNTRACED))) {
				*reaped_pid = (int32_t) child->pid;
				*wait_status = child->job_status;
				child->job_status = 0;
				platform_irq_restore64(irq);
				return 0;
			}
			if (child->state != PROCESS_ZOMBIE64) { continue; }
			*reaped_pid = (int32_t) child->pid;
			*wait_status = child->wait_status;
			memzero(child, sizeof(*child));
			platform_irq_restore64(irq);
			return 0;
		}
		if (!children || (options & PROCESS64_WAIT_NOHANG)) {
			if (children) { *reaped_pid = 0; }
			platform_irq_restore64(irq);
			return children ? 0 : -10;
		}
		if (parent != &init_process64 && parent == process64_current()) {
			status = process64_wait_on64(&parent->waiter);
			platform_irq_restore64(irq);
			if (status != 0) { return status; }
			continue;
		}
		/* A kernel task that waits for a process. */
		if (parent != &init_process64 && process64_interrupted64(&parent->thread)) {
			platform_irq_restore64(irq);
			return -4;
		}
		if (task == NULL) {
			platform_irq_restore64(irq);
			return -22;
		}
		/* Register and prepare sleep with the condition still protected. */
		parent->waiter = task;
		status = task_sleep_prepare64(task);
		if (status != 0) { parent->waiter = NULL; }
		platform_irq_restore64(irq);
		if (status != 0) { return status; }
		status = task_sleep_commit64(task);
		irq = platform_irq_save64();
		parent->waiter = NULL;
		platform_irq_restore64(irq);
		if (status != 0) { return status; }
	}
}

/* Both with IRQs off. The task leaves its process on the kernel's root. */
static void attach_task64(struct TASK64 *task, struct PROCESS_THREAD64 *thread)
{
	task->process = thread->process;
	task->thread = thread;
	task->is_user = 1;
	task->entry_stack_base = thread->entry_storage.kernel_address;
	task->entry_stack_size = thread->entry_storage.size;
	thread->task = task;
	process64_switch_task64(task);
}

static void detach_task64(struct TASK64 *task, struct PROCESS_THREAD64 *thread)
{
	task->process = NULL;
	task->thread = NULL;
	task->is_user = 0;
	task->kernel_rsp = 0;
	task->entry_stack_base = 0;
	task->entry_stack_size = 0;
	task->context.stack_pointer = 0;
	task->context.thread_pointer = 0;
	task->context.readonly_thread_pointer = 0;
	platform_user_tls64(0);
	thread->task = NULL;
	process64_switch_task64(task);
}

/* IRQs off, before and after: the assembly comes back to this kernel stack. */
static int resume_thread64(struct TASK64 *task, struct PROCESS_THREAD64 *thread)
{
	task->context.thread_pointer = thread->fork_context.tls;
	task->context.readonly_thread_pointer = thread->fork_context.readonly_tls;
	platform_user_tls64(thread->fork_context.tls);
	return platform_user_resume64(&thread->fork_context, &thread->saved_kernel_rsp);
}

int process64_run_prepared(struct PROCESS64 *process)
{
	struct TASK64 *task = task_now64();
	uint64_t irq = platform_irq_save64();
	int status;
	int resume;

	if (!process_owned64(process) || process->state != PROCESS_READY64 ||
		task == NULL || task->process != NULL || process->thread.task != NULL ||
		process->waiter != NULL) {
		platform_irq_restore64(irq);
		return -22;
	}
	if (process->thread.runner == NULL && console64_close_requested(process->console)) {
		platform_irq_restore64(irq);
		return -125;
	}
	runtime_ready64 = 1;
	process->state = PROCESS_RUNNING64;
	process->started = 1;
	attach_task64(task, &process->thread);
	resume = process->thread.runner != NULL;
	for (;;) {
		struct PROCESS_IMAGE64 *next;

		status = resume ? resume_thread64(task, &process->thread) :
			enter_user_mode64(process->memory->entry, process->thread.initial_rsp,
				process->thread.initial_argc, process->thread.initial_argv, GDT64_USER_CODE,
				GDT64_USER_DATA, &process->thread.saved_kernel_rsp);
		/* Assembly returns to the runner's kernel stack with IRQs disabled.
		 * The process and its image last until its other threads are gone;
		 * each wakes this task as it parks.
		 */
		process->thread.exited = 1;
		while (process->thread_count != 0) {
			if (task_sleep_prepare64(task) != 0 || task_sleep_commit64(task) != 0) {
				__builtin_trap();
			}
		}
		next = process->exec_next;
		if (process->exited || next == NULL) { break; }
		process->exec_next = NULL;
		platform_irq_restore64(irq);
		status = process64_exec_commit64(next, NULL);
		irq = platform_irq_save64();
		/* Only a close refuses it now. */
		if (status != 0) { process64_terminate_current(PROCESS64_EXIT_CLOSED, 15); break; }
		resume = 0;
	}
	if (!process->exited) { process64_exit_current(status); }
	detach_task64(task, &process->thread);
	process->state = PROCESS_REAP64;
	process_reparent64(process);
	signal64_orphans(process);
	tty64_session_end(process);
	platform_irq_restore64(irq);
	process_wake_parent64(1);
	collect_threads64();
	if (process->thread.runner != NULL) {
		/* Not left to collect: a pipe's other end may be waiting for it. */
		process_files_close64(process, 0);
		return 0;
	}
	console64_set_raw_con(process->console, 0);
	console64_tty_detach(process->console);
	process_files_close64(process, 0);
	if (process_finish64(process) != 0) {
		irq = platform_irq_save64();
		process->reap_pending = 1;
		platform_irq_restore64(irq);
	}
	return 0;
}

static int run_console_process64(struct PROCESS64 *process, int status)
{
	uint64_t irq;

	if (status != 0) { goto cleanup; }
	process->console_owner = 1;
	status = process64_run_prepared(process);
	if (status != 0) {
		if (status == -125) { status = PROCESS64_EXIT_CLOSED; }
		goto cleanup;
	}
	/* The console task owns this synchronous result. It has no user parent
	 * waiting for a zombie, so consume it here or after a retained free retry.
	 */
	irq = platform_irq_save64();
	status = process->exit_status;
	if (process->state == PROCESS_ZOMBIE64) { memzero(process, sizeof(*process)); }
	else { process->auto_reap = 1; }
	platform_irq_restore64(irq);
	return status;
cleanup:
	if (process != NULL && process64_discard_prepared(&process) != 0) {
		irq = platform_irq_save64();
		process->reap_pending = 1;
		platform_irq_restore64(irq);
	}
	return status;
}

int process64_exec_file(const char *path, const char *cmdline,
	struct CONSOLE64 *console)
{
	struct PROCESS64 *process = NULL;
	struct TASK64 *task = task_now64();
	int status;

	if (task == NULL || task->process != NULL) { return -4; }
	if (console64_close_requested(console)) { return PROCESS64_EXIT_CLOSED; }
	process64_collect();
	status = process64_prepare_file(path, cmdline, console, &process);
	return run_console_process64(process, status);
}

int process64_launch_init64(struct CONSOLE64 *console)
{
	struct PROCESS64 *process = NULL;
	struct TTY64 *tty = NULL;
	uint64_t irq;
	int status;

	if (console == NULL || task_now64() == NULL || process64_current() != NULL) {
		return -22;
	}
	process64_collect();
	status = process64_reserve_child(NULL, &process);
	if (status != 0) { return status; }
	process->console = console;
	status = process_file_stdio64(process, console);
	if (status == 0) { status = process64_prepare_init64(process); }
	if (status == 0) {
		status = user_backing_alloc64(&process->thread.entry_storage, PROCESS64_ENTRY_STACK_SIZE);
	}
	if (status == 0) {
		tty = tty64_create(process->sid, process->pgid);
		if (tty == NULL) { status = -23; }
	}
	if (tty != NULL) {
		irq = platform_irq_save64();
		process_file_set_terminal64(process, tty);
		process->state = PROCESS_READY64;
		platform_irq_restore64(irq);
		console64_tty_attach(console, tty);
		tty64_put(tty);
	}
	status = run_console_process64(process, status);
	/* A close during loading can prevent entry and the usual detach. */
	if (status < 0 || status == PROCESS64_EXIT_CLOSED) { console64_tty_detach(console); }
	return status;
}

int process64_discard_prepared(struct PROCESS64 **result)
{
	struct PROCESS64 *process;
	int status;
	uint64_t irq;

	if (result == NULL) { return -22; }
	process = *result;
	if (process == NULL) { return 0; }
	if (!process_owned64(process) || process->started ||
		(process->state != PROCESS_LOADING64 && process->state != PROCESS_READY64 &&
		process->state != PROCESS_REAP64)) { return -22; }
	if (process->waiter != NULL) { return -16; }
	status = address_space_destroy64(&process->memory->space);
	if (status == -16) { return status; }
	irq = platform_irq_save64();
	process->state = PROCESS_REAP64;
	platform_irq_restore64(irq);
	if (status != 0) { return status; }
	status = process_release64(process);
	if (status != 0) { return status; }
	irq = platform_irq_save64();
	process_reparent64(process);
	memzero(process, sizeof(*process));
	*result = NULL;
	platform_irq_restore64(irq);
	process_wake_parent64(1);
	return 0;
}

int process64_prepare_file(const char *path, const char *cmdline,
	struct CONSOLE64 *console, struct PROCESS64 **result)
{
	char name[FD64_NAME_MAX];
	struct PROCESS64_ARGS args;
	struct PROCESS64 *process;
	uint64_t irq;
	int status;

	if (result == NULL || *result != NULL) { return -22; }
	status = copy_program_name64(path, name, sizeof(name));
	if (status != 0) { return status; }
	status = parse_args64(cmdline != NULL ? cmdline : path, &args);
	if (status != 0) { return status; }
	process = process_alloc();
	if (process == NULL) { return -11; }
	*result = process;
	process->console = console;
	status = console != NULL ? process_file_stdio64(process, console) : 0;
	if (status == 0) { status = address_space_create64(&process->memory->space); }
	if (status == 0) { status = elf64_prepare_image(name, process); }
	if (status != 0) { goto failed; }
	status = user_backing_alloc64(&process->memory->stack_storage,
		0x10000);
	if (status != 0) { goto failed; }
	process->memory->stack.base = USER_STACK_BASE64;
	process->memory->stack.size = process->memory->stack_storage.size;
	process->memory->stack_backing = process->memory->stack_storage.kernel_address;
	status = user_backing_alloc64(&process->memory->heap_storage,
		USER_HEAP_END64 - USER_HEAP_BASE64);
	if (status != 0) { goto failed; }
	process->memory->heap.base = USER_HEAP_BASE64;
	process->memory->heap.size = process->memory->heap_storage.size;
	process->memory->heap_backing = process->memory->heap_storage.kernel_address;
	process->memory->heap_next = USER_HEAP_BASE64;
	status = setup_args64(process, &args, &process->thread.initial_rsp, &process->thread.initial_argv);
	if (status != 0) { goto failed; }
	process->thread.initial_argc = args.argc;
	status = address_space_map_backing64(process->memory->space, process->memory->stack.base,
		&process->memory->stack_storage, 0, process->memory->stack.size, USER_READ64 | USER_WRITE64);
	if (status == 0) {
		status = address_space_map_backing64(process->memory->space, process->memory->heap.base,
			&process->memory->heap_storage, 0, process->memory->heap.size, USER_READ64 | USER_WRITE64);
	}
	if (status != 0) { goto failed; }
	status = user_backing_alloc64(&process->thread.entry_storage, PROCESS64_ENTRY_STACK_SIZE);
	if (status != 0) { goto failed; }
	irq = platform_irq_save64();
	process->state = PROCESS_READY64;
	platform_irq_restore64(irq);
	return 0;
failed:
	/* One bounded unwind attempt. A retained handle must be retried by its owner. */
	(void) process64_discard_prepared(result);
	return status;
}

/* A forked process or a further thread owns an independent scheduler stack.
 * Only the collector may free it, after this runner has detached and parked
 * with IRQs still disabled.
 */
static void runner64(void)
{
	struct TASK64 *task = task_now64();
	struct PROCESS_THREAD64 *thread = NULL;
	struct PROCESS64 *process;
	uint64_t irq = platform_irq_save64();

	for (size_t i = 0; i < THREAD64_SLOTS && thread == NULL; i++) {
		thread = process64_thread_slot64(i);
		if (thread != NULL && thread->runner != task) { thread = NULL; }
	}
	if (thread == NULL) { __builtin_trap(); }
	process = thread->process;
	if (thread == &process->thread) {
		platform_irq_restore64(irq);
		if (process64_run_prepared(process) != 0) { __builtin_trap(); }
		platform_irq_disable64();
		process->reap_pending = 1;
	} else {
		attach_task64(task, thread);
		if (!process64_ending64(thread)) { (void) resume_thread64(task, thread); }
		thread->exited = 1;
		detach_task64(task, thread);
		thread->state = THREAD_DEAD64;
		/* The first thread cannot run, nor free the process, before the sleep. */
		process->thread_count--;
		if (process->thread.task != NULL) { (void) task_run64(process->thread.task, -1, 0); }
	}
	(void) task_sleep64(task);
	/* No caller may wake this detached runner; collect owns its task. */
	__builtin_trap();
}

/* Give the thread an entry stack and a parked task that will run it. */
static int prepare_runner64(struct PROCESS_THREAD64 *thread)
{
	int status = user_backing_alloc64(&thread->entry_storage, PROCESS64_ENTRY_STACK_SIZE);

	if (status != 0) { return status; }
	thread->runner = task_alloc64();
	if (thread->runner == NULL) { return -11; }
	status = user_backing_alloc64(&thread->runner_storage, TASK64_STACK_SIZE);
	if (status == 0) {
		status = task_set_entry64(thread->runner, runner64,
			thread->runner_storage.kernel_address, thread->runner_storage.size);
	}
	/* task_kill owns the scheduler stack from this point, including retries. */
	if (status == 0) { memzero(&thread->runner_storage, sizeof(thread->runner_storage)); }
	return status;
}

int64_t process64_thread_user64(const void *frame, const void *fp, uintptr_t entry,
	uintptr_t stack, uintptr_t tls, uintptr_t argument)
{
	struct PROCESS64 *process = process64_current();
	struct PROCESS_THREAD64 *self = process64_current_thread(), *thread = NULL;
	uint64_t irq;
	int64_t tid;
	int status;

	if (process == NULL || process->memory->abi != UNIX64_ABI_VERSION) { return -38; }
	if ((stack & 15) != 0 || (tls & 15) != 0) { return -22; }
	if (stack < 16 || !process64_user_write_valid((void *) (stack - 16), 16) ||
		!process64_user_write_valid((void *) tls, 16) ||
		address_space_validate64(process->memory->space, entry, 1, USER_EXEC64) != 0) {
		return -14;
	}
	collect_threads64();
	irq = platform_irq_save64();
	for (size_t i = 0; i < THREAD64_POOL && thread == NULL; i++) {
		if (thread_pool64[i].state == THREAD_FREE64) { thread = &thread_pool64[i]; }
	}
	if (thread == NULL || process->thread_count + 1 >= PROCESS64_THREADS) {
		platform_irq_restore64(irq);
		return -11;
	}
	/* Counted from here on, so that the process waits for it. */
	thread->state = THREAD_REAP64;
	thread->process = process;
	thread->tid = take_pid64();
	tid = thread->tid;
	process->thread_count++;
	platform_irq_restore64(irq);
	status = prepare_runner64(thread);
	if (status != 0) {
		int released = thread_release64(thread) == 0;

		irq = platform_irq_save64();
		if (released) { memzero(thread, sizeof(*thread)); }
		else { thread->state = THREAD_DEAD64; }
		process->thread_count--;
		if (process->thread.task != NULL) { (void) task_run64(process->thread.task, -1, 0); }
		platform_irq_restore64(irq);
		return status;
	}
	platform_user_capture64(&thread->fork_context, frame, fp, 1);
	platform_user_start64(&thread->fork_context, entry, stack, tls, argument);
	thread->signals.blocked = self->signals.blocked;
	irq = platform_irq_save64();
	thread->state = THREAD_LIVE64;
	/* It has never run, so there is room for it: see MAX_TASKS64_LV. */
	if (task_run64(thread->runner, (int) self->task->level, (int) self->task->priority) != 0) {
		__builtin_trap();
	}
	platform_irq_restore64(irq);
	return tid;
}

void process64_thread_exit64(uintptr_t flag)
{
	const int32_t one = 1;

	/* User mode is over for this thread, so whoever sees the flag may take
	 * its stack and TLS away. A bad address only means nobody is told.
	 */
	if (flag != 0 && copy_to_user64((void *) flag, &one, sizeof(one)) == 0) {
		(void) unix_futex_wake64(flag);
	}
	process64_current_thread()->exited = 1;
}

int64_t process64_fork_user64(const void *frame, const void *fp)
{
	struct PROCESS64 *parent = process64_current(), *child = NULL;
	struct PROCESS_IMAGE64 *source, *target;
	struct USER_PAGE64 page;
	uint64_t irq;
	int status;
	int64_t pid;

	if (parent == NULL || parent->memory->abi != UNIX64_ABI_VERSION || frame == NULL) {
		return -38;
	}
	process64_collect();
	status = process64_reserve_child(parent, &child);
	if (status != 0) { return status; }
	child->console = parent->console;
	irq = platform_irq_save64();
	child->credentials = parent->credentials;
	platform_irq_restore64(irq);
	signal64_fork(parent, child);
	source = parent->memory; target = child->memory;
	platform_user_capture64(&child->thread.fork_context, frame, fp, 1);
	(void) mutex64_lock(&source->mm_mutex);
	status = address_space_clone64(source->space, &target->space);
	(void) mutex64_unlock(&source->mm_mutex);
	if (status != 0) { goto failed; }
	/* Only scalar image metadata is copied. Clone owns all mapped backing;
	 * the child's embedded backing descriptors remain empty and stable.
	 */
	copy_bytes(&target->entry, &source->entry,
		sizeof(*target) - offsetof(struct PROCESS_IMAGE64, entry));
	status = address_space_query64(target->space, target->heap.base, &page);
	if (status != 0) { goto failed; }
	target->heap_backing = page.kernel_address;
	status = address_space_query64(target->space, target->stack.base, &page);
	if (status != 0) { goto failed; }
	target->stack_backing = page.kernel_address;
	status = prepare_runner64(&child->thread);
	if (status != 0) { goto failed; }
	status = process_file_inherit64(parent, child);
	if (status != 0) { goto failed; }
	irq = platform_irq_save64();
	if (console64_close_requested(parent->console)) { status = -4; }
	else {
		child->state = PROCESS_READY64;
		status = task_run64(child->thread.runner, (int) task_now64()->level,
			(int) task_now64()->priority);
	}
	if (status == 0) { child->started = 1; }
	pid = child->pid;
	platform_irq_restore64(irq);
	if (status == 0) { return pid; }
failed:
	if (process64_discard_prepared(&child) != 0) {
		irq = platform_irq_save64();
		child->reap_pending = 1;
		platform_irq_restore64(irq);
	}
	return status;
}

int64_t process64_wait_user64(int64_t pid, void *output, uint64_t options)
{
	struct USER_ACCESS64 access = {0};
	int32_t reaped = 0, status_value = 0;
	int status;

	if (pid > INT32_MAX || pid < -INT32_MAX || options > UINT32_MAX) { return -22; }
	/* Freeze the destination before consuming a zombie. A failed preflight
	 * leaves it waitable; the lease guarantees copyout across a blocking wait.
	 */
	if (output != NULL) {
		status = user_access_begin64(&access, output, sizeof(status_value), USER_WRITE64);
		if (status != 0) { return status; }
	}
	status = process64_wait_child(process64_current(), (int32_t) pid,
		(unsigned int) options, &reaped, &status_value);
	if (status == 0 && reaped != 0 && output != NULL) {
		status = copy_to_user_access64(&access, &status_value, sizeof(status_value));
	}
	user_access_end64(&access);
	return status != 0 ? status : reaped;
}

int process64_wait_on64(const void *channel)
{
	return process64_wait_time64(channel, 0);
}

int process64_wait_time64(const void *channel, uint64_t ticks)
{
	struct PROCESS_THREAD64 *thread = process64_current_thread();
	struct TASK64 *task = task_now64();
	int status;

	if (thread == NULL || channel == NULL) { return -22; }
	if (process64_interrupted64(thread)) { return -4; }
	/* IRQs stay off from the caller's check to the switch: no lost wake. */
	thread->channel_start = unix_ticks64();
	thread->channel_ticks = ticks;
	thread->channel = channel;
	status = task_sleep_prepare64(task);
	if (status == 0) { status = task_sleep_commit64(task); }
	thread->channel = NULL;
	return status;
}

int process64_wait_any64(uint64_t ticks)
{
	return process64_wait_time64(process_table, ticks);
}

void process64_wake_on64(const void *channel)
{
	uint64_t irq = platform_irq_save64();

	for (size_t i = 0; i < THREAD64_SLOTS; i++) {
		struct PROCESS_THREAD64 *thread = process64_thread_slot64(i);

		/* NOTE: pollers wake for every event and look again; with this few
		 * threads that beats keeping a list for each.
		 */
		if (thread != NULL && thread->task != NULL &&
			(thread->channel == channel || thread->channel == process_table)) {
			(void) task_run64(thread->task, -1, 0);
		}
	}
	platform_irq_restore64(irq);
}

void process64_wake_tick64(void)
{
	uint64_t irq = platform_irq_save64();

	signal64_tick64();
	for (size_t i = 0; i < THREAD64_SLOTS; i++) {
		struct PROCESS_THREAD64 *thread = process64_thread_slot64(i);

		/* An exited thread waits in the kernel for others, not for these. */
		if (thread == NULL || thread->task == NULL || thread->exited) { continue; }
		if ((process64_signal_pending64(thread) && !thread->process->stopped) ||
			process64_ending64(thread) ||
			(thread->channel != NULL && thread->channel_ticks != 0 &&
			unix_ticks64() - thread->channel_start >= thread->channel_ticks) ||
			(thread->runner != NULL && console64_close_requested(thread->process->console))) {
			(void) task_run64(thread->task, -1, 0);
		}
	}
	platform_irq_restore64(irq);
}
