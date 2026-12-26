#ifndef MOWKOW64_PROCESS64_H
#define MOWKOW64_PROCESS64_H

#include <address_space64.h>
#include <arch/user_context64.h>
#include <credentials64.h>
#include <fd64.h>
#include <mutex64.h>
#include <signal64.h>
#include <stddef.h>
#include <stdint.h>
#include <vfs64.h>

#define PROCESS64_MAX_FILES 32
#define PROCESS64_MAX_ARGS 8
/* Includes the terminating NUL; MAX_ARGS includes argv[0] when present. */
#define PROCESS64_CMDLINE_MAX 1024U
#define PROCESS64_ERR_ARGS (-7)
#define PROCESS64_ERR_INVALID (-22)
#define PROCESS64_ERR_STACK (-34)
#define PROCESS64_EXIT_FAULT_BASE 128
#define PROCESS64_EXIT_CLOSED 143
#define PROCESS64_ENTRY_STACK_SIZE 65536U
#define PROCESS64_MAX 32U
/* Threads of one process, and those beyond the first of all processes. */
#define PROCESS64_THREADS 16U
#define THREAD64_POOL 32U
/* Every thread there can be, for walks with process64_thread_slot64(). */
#define THREAD64_SLOTS (PROCESS64_MAX - 1 + THREAD64_POOL)
#define PROCESS64_PID_MAX 0x7fffffffU
#define PROCESS64_WAIT_NOHANG 1U
#define PROCESS64_WAIT_UNTRACED 2U
#define PROCESS64_WAIT_CONTINUED 8U

struct PROCESS64_RANGE {
	uintptr_t base;
	size_t size;
};

struct PROCESS64_FILE {
	int used;
	/* An open in progress owns the number; it is not a descriptor yet. */
	int reserved;
	int cloexec;
	/* Every used slot, stdio included, owns one OFD reference. */
	struct UNIX_FILE64 *shared;
};

struct CONSOLE64;
struct TASK64;
struct TTY64;

enum PROCESS_STATE64 {
	PROCESS_FREE64, PROCESS_LOADING64, PROCESS_READY64,
	PROCESS_RUNNING64, PROCESS_REAP64, PROCESS_ZOMBIE64
};

enum THREAD_STATE64 { THREAD_FREE64, THREAD_LIVE64, THREAD_DEAD64, THREAD_REAP64 };

/* TASK64 owns CPU/FP context and the scheduler stack; this object owns
 * user-entry state, the privilege stack and what a syscall in progress needs.
 * A process embeds its first thread, whose task also takes the process down:
 * it leaves only after all others. Those come from a pool and park when dead
 * until process64_collect() frees them.
 */
struct PROCESS_THREAD64 {
	/* Of pool entries only. */
	enum THREAD_STATE64 state;
	struct PROCESS64 *process;
	/* The process ID for the first thread, otherwise from the same numbers. */
	uint32_t tid;
	/* It will not see user mode again, whatever the process does. */
	int exited;
	struct TASK64 *task;
	/* The kernel task made for a forked process or a further thread. It is
	 * parked before collect kills it and releases its stack.
	 */
	struct TASK64 *runner;
	struct USER_BACKING64 runner_storage;
	struct USER_BACKING64 entry_storage;
	uintptr_t initial_rsp;
	uintptr_t initial_argv;
	size_t initial_argc;
	uintptr_t saved_kernel_rsp;
	/* Where a runner enters user mode. */
	struct USER_CONTEXT64 fork_context;
	/* Supervisor-only syscall snapshot, retained for reuse until teardown. */
	struct USER_BACKING64 io_storage;
	int io_ready;
	uint8_t io_empty;
	/* What process64_wait_on64() sleeps on, else NULL. */
	const void *channel;
	/* When that sleep began and how long it may last, 0 without limit. */
	uint64_t channel_start;
	uint64_t channel_ticks;
	/* See credentials64_begin(). */
	struct UNIX_CREDENTIALS64 credentials;
	struct THREAD64_SIGNALS signals;
};

/* Stable descriptor banks: exec switches pointers, never mapped backing owners. */
struct PROCESS_IMAGE64 {
	struct ADDRESS_SPACE64 *space;
	/* Held to change the mmap window or to copy the space, by any thread. */
	struct MUTEX64 mm_mutex;
	struct USER_BACKING64 image_storage;
	struct USER_BACKING64 stack_storage;
	struct USER_BACKING64 heap_storage;
	struct USER_BACKING64 elf_snapshot;
	uintptr_t entry;
	struct PROCESS64_RANGE image;
	struct PROCESS64_RANGE stack;
	struct PROCESS64_RANGE heap;
	uintptr_t stack_backing;
	uintptr_t heap_backing;
	uintptr_t heap_next;
	/* Internal libc arena: head stores page count, tails are UINT16_MAX. */
	uint16_t anon_pages[UNIX_HEAP_SIZE64 / USER_PAGE_SIZE64];
	uint32_t abi;
	uintptr_t phdr;
	uint16_t phnum;
	uintptr_t tls_address;
	size_t tls_filesz;
	size_t tls_memsz;
	size_t tls_align;
	uintptr_t initial_rsp;
};

struct PROCESS64 {
	enum PROCESS_STATE64 state;
	struct PROCESS_THREAD64 thread;
	struct PROCESS_IMAGE64 *memory;
	struct PROCESS_IMAGE64 images[2];
	/* Threads beyond the first that have not parked. irq-save. */
	unsigned int thread_count;
	/* The thread inside exec: images[] and exec_storage are its own. */
	struct PROCESS_THREAD64 *exec_thread;
	/* Exec is about to commit: every other thread must leave. */
	int exec_alone;
	/* The image a further thread left for the first one to enter. */
	struct PROCESS_IMAGE64 *exec_next;
	uint32_t exec_blocked;
	/* Exec argument snapshot; retained when a free fails, never user-mapped. */
	struct USER_BACKING64 exec_storage;
	int reap_pending;
	uint32_t pid;
	uint32_t parent_pid;
	/* A kernel task in wait. The process's own threads sleep on this address. */
	struct TASK64 *waiter;
	int started;
	int orphan;
	int auto_reap;
	int console_owner;
	int wait_status;
	/* Process group and session, IDs of their first members. */
	uint32_t pgid;
	uint32_t sid;
	/* setpgid may no longer move it from outside. */
	int execed;
	int stopped;
	/* A stop or continue WAITPID has not reported yet, in its encoding. */
	int job_status;
	int exited;
	int exit_status;
	/* irq-save */
	struct UNIX_CREDENTIALS64 credentials;
	struct PROCESS64_SIGNALS signals;
	/* All threads share these. irq-save guards the table; whoever sleeps in
	 * an operation holds its own reference, see process_file_hold64().
	 */
	struct PROCESS64_FILE files[PROCESS64_MAX_FILES];
	/* Working directory, NULL and "" meaning "/", guarded and held alike:
	 * chdir replaces it, fork takes a reference, exec keeps it,
	 * process_files_close64(process, 0) releases it. cwd_path is the
	 * canonical text getcwd reports.
	 * NOTE: text, not a name chain, so a rename of an ancestor would leave
	 * it stale; derive it from dentries once rename exists.
	 */
	struct VFS_NODE64 *cwd;
	/* Set under irq-save, UNIX64_SYS_UMASK. */
	uint32_t umask;
	char cwd_path[VFS_PATH_MAX64];
	/* stdin/stdout이 향할 콘솔. 앱을 띄운 콘솔이지 그때그때 활성인 콘솔이
	   아니다 -- 콘솔 2에서 띄운 앱이 콘솔 1에 찍으면 안 된다. */
	struct CONSOLE64 *console;
};

/* Inactive image only. Failed cleanup retains every unreleased descriptor. */
int process64_release_image(struct PROCESS_IMAGE64 *image);
/* Current process only. Snapshot user vectors, prepare an inactive bank, then
 * atomically commit. Success requires the caller to replace its user frame.
 */
int process64_execve_user64(const char *path, const void *argv, const void *envp);
/* execve_user64() left the new image to the process's first thread, because a
 * further one called it: the caller must leave user mode for good.
 */
#define PROCESS64_EXEC_HANDED 1
/* First thread, without company: switch to `next` and retire the old image, or
 * discard `next` on failure.
 */
int process64_exec_commit64(struct PROCESS_IMAGE64 *next, struct TTY64 *tty);
int process64_set_tls64(uintptr_t pointer);
int64_t process64_fork_user64(const void *frame, const void *fp);
int64_t process64_wait_user64(int64_t pid, void *status, uint64_t options);
int process64_signal_set64(uintptr_t handler, uintptr_t restorer);
int process64_signal_user64(uint64_t number, void *frame, void *fp);
int process64_signal_send64(int64_t pid);
/* A signal the thread does not block, sent to it or its process. */
int process64_signal_pending64(const struct PROCESS_THREAD64 *thread);
/* A signal, a close, or the end of the process or thread wants the kernel left:
 * blocking calls give up with -EINTR. IRQ-safe.
 */
int process64_interrupted64(const struct PROCESS_THREAD64 *thread);
/* The thread is leaving for good, alone or with its process. IRQ-safe. */
int process64_ending64(const struct PROCESS_THREAD64 *thread);
/* Start a thread of the current process at `entry`, called with `argument`, on
 * the 16-aligned `stack` end. frame and fp are the creator's, whose mask the
 * thread takes. Returns its ID.
 */
int64_t process64_thread_user64(const void *frame, const void *fp, uintptr_t entry,
	uintptr_t stack, uintptr_t tls, uintptr_t argument);
/* The calling thread never returns to user mode: store 1 to `flag`, if any, and
 * wake its futex. A process without threads exits with 0.
 */
void process64_thread_exit64(uintptr_t flag);
/* IRQ-off native return only: deliver after kernel continuations unwind. */
int process64_native_return64(void *frame, void *fp);
/* Sleep until process64_wake_on64(channel). The caller holds irq-save, has
 * just found its condition false, and checks it again afterwards: wakes may be
 * spurious. Returns 0 with IRQs still off, or -EINTR without sleeping when a
 * signal or a console close is pending. Current process, task context.
 */
int process64_wait_on64(const void *channel);
/* The same, but wakes after `ticks` at the latest unless that is 0. */
int process64_wait_time64(const void *channel, uint64_t ticks);
/* The same until a wake on whatever channel. */
int process64_wait_any64(uint64_t ticks);
/* Let every thread of the process look at its state again. IRQ-safe. */
void process64_wake_threads64(const struct PROCESS64 *process);
/* Wake every thread sleeping on channel. IRQ-safe, never sleeps. */
void process64_wake_on64(const void *channel);
/* Wake whoever waits for this process's children. IRQ-safe. */
void process64_wake_parent64(struct PROCESS64 *parent);
/* IRQ-safe retry of signal/close/exit wakes for threads and waiters. */
void process64_wake_tick64(void);

/* Console task only. Boot a fresh session on the UNIX root. */
int process64_launch_init64(struct CONSOLE64 *console);
/* Call on a freshly reserved process. Discard its handle on failure. */
int process64_prepare_init64(struct PROCESS64 *process);
/* Kernel-owned NUL-terminated input; NULL cmdline uses path as the command line.
   Oversized names/lines or excess arguments return PROCESS64_ERR_ARGS. */
int process64_exec_file(const char *path, const char *cmdline,
	struct CONSOLE64 *console);
/* Prepare only: no root switch, task attachment, or user execution. One task
 * owns each handle. *result starts NULL; a non-NULL result on failure retains
 * resources and must be discarded again.
 */
int process64_prepare_file(const char *path, const char *cmdline,
	struct CONSOLE64 *console, struct PROCESS64 **result);
/* Inactive prepared processes only; failed frees retain the handle and slot. */
int process64_discard_prepared(struct PROCESS64 **process);
/* Task-context lifecycle API; kernel pointers only. reserve publishes no child
 * to wait until run_prepared starts it. NULL parent selects kernel PID 1.
 * Slot exhaustion is -EAGAIN; mm backing/table exhaustion remains -ENOMEM.
 */
int process64_reserve_child(struct PROCESS64 *parent, struct PROCESS64 **result);
/* Runs on the calling, unattached scheduler task, independent of console slots.
 * Keeps the detached exit record for wait; returns 0 on execution completion
 * and negative errno before entry. Failed release is retried by collect.
 * A successful run transfers the handle to wait/init collection; the runner
 * must not dereference it after return.
 */
int process64_run_prepared(struct PROCESS64 *process);
/* pid as for waitpid: > 0 one child, -1 any, 0 the caller's group, < -1 group
 * -pid. Outputs are unchanged on error. UNTRACED and CONTINUED also report,
 * once each, a child that stopped or continued; it stays a child.
 * Returns 0 with reaped_pid=0 when NOHANG finds only live children.
 * Any number of the parent's threads may wait, but only one kernel task for
 * PID 1; a second gets -EBUSY.
 * A console close interrupts blocking wait with -EINTR; caller unwinds to
 * the user-return boundary before termination. Kernel waiters own their task
 * for the entire call.
 */
int process64_wait_child(struct PROCESS64 *parent, int32_t pid,
	unsigned int options, int32_t *reaped_pid, int32_t *wait_status);
/* Bounded task-context retry and kernel PID 1 orphan collection, no IRQ caller. */
void process64_collect(void);
/* IRQ-off scheduler/entry boundary. No allocation or sleeping. */
void process64_switch_task64(const struct TASK64 *task);
uintptr_t process64_entry_stack_top(void);
/* IRQ-off return boundary only; never abandon a suspended kernel operation. */
int process64_return_to_user64(int user_mode);
/* Task context, outside GUI guards. Retry detached frees once; -16 while owned. */
int process64_reap_console64(const struct CONSOLE64 *console);
/* IRQ-safe ownership query, including detached cleanup in progress. */
int process64_console_busy64(const struct CONSOLE64 *console);
struct PROCESS64 *process64_current(void);
/* For walks under irq-save: a table entry, NULL if free or past the end. */
struct PROCESS64 *process64_slot64(size_t index);
/* The same for threads below THREAD64_SLOTS; an attached one has a task. */
struct PROCESS_THREAD64 *process64_thread_slot64(size_t index);
/* NULL without a process. */
struct PROCESS_THREAD64 *process64_current_thread(void);
/* Current task only, no nested use. Lazily grows a supervisor-only I/O buffer
 * up to the largest user range. Failed frees retain ownership; return NULL.
 * Size zero returns a valid kernel address without allocating.
 */
void *process64_io_buffer(size_t size);
/* Requires a current process and a non-NULL pointer. The whole buffer must fit
   one nonempty image/stack/heap range with nonzero base and valid end.
   Ranges are not joined; nonempty ranges also require readable mapped pages.
   For size 0, the pointer must be within such a range or at its end. */
int process64_user_range_valid(const void *ptr, size_t size);
/* Same range contract, requiring writable leaves for kernel output. */
int process64_user_write_valid(void *ptr, size_t size);
/* Mark termination from SYS_EXIT, user fault or close at a user-return boundary.
   Release terminal/files/memory after returning to exec's kernel frame. */
void process64_exit_current(int status);
/* Preserve legacy console status, record signal termination separately for wait. */
void process64_terminate_current(int status, unsigned int signal);
uintptr_t process64_current_exit_rsp(void);
int process64_current_exit_status(void);

#endif
