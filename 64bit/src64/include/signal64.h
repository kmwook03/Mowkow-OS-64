#ifndef MOWKOW64_SIGNAL64_H
#define MOWKOW64_SIGNAL64_H

#include <arch/user_context64.h>
#include <stdint.h>
#include <uapi/unix64.h>

struct PROCESS64;

/* 1..31 are the UAPI signals; 32 is libc's internal one (SIGNAL_SET). */
#define SIGNAL_COUNT64 32
#define SIGNAL_BIT64(number) (1U << ((number) - 1))
/* Handlers interrupting handlers. Beyond this depth signals stay pending. */
#define SIGNAL_FRAMES64 4

struct SIGNAL_ACTION64 {
	uintptr_t handler;
	uintptr_t restorer;
	uint32_t mask;
	uint32_t flags;
};

/* What a handler's return restores. Kept here, never on the user stack, so
 * SIGNAL_RETURN imports nothing. A handler left by longjmp never returns; its
 * frame is dropped once the user stack is above it.
 */
struct SIGNAL_FRAME64 {
	struct USER_CONTEXT64 context;
	uintptr_t return_sp;
	uint32_t blocked;
};

/* Sets hold SIGNAL_BIT64s. irq-save protects pending; the rest changes only
 * in the process's own execution flow.
 */
struct PROCESS64_SIGNALS {
	uint32_t pending;
	uint32_t blocked;
	/* Derived from actions: these are dropped when sent. */
	uint32_t ignored;
	/* SIGSUSPEND runs under its own mask; this is the caller's. */
	uint32_t resume_blocked;
	int suspended;
	/* The next call is an interrupted POLL again; it began at poll_start. */
	int poll_again;
	uint64_t poll_start;
	/* A syscall that returned EINTR and may be issued again, else 0. */
	uint64_t restart_number;
	uint64_t restart_argument;
	unsigned int depth;
	struct SIGNAL_ACTION64 actions[SIGNAL_COUNT64];
	struct SIGNAL_FRAME64 frames[SIGNAL_FRAMES64];
};

/* Process lifecycle: fresh defaults, fork's copy, exec's reset. */
void signal64_init(struct PROCESS64 *process);
void signal64_fork(const struct PROCESS64 *parent, struct PROCESS64 *child);
void signal64_exec(struct PROCESS64 *process);

/* Sending is IRQ-safe and never sleeps. Only UNIX processes take signals. */
void signal64_send(struct PROCESS64 *process, unsigned int number);
/* 0, or -ESRCH if no process is in the group. number 0 only looks. */
int signal64_send_group(uint32_t pgid, unsigned int number);
/* The child stopped, continued (job != 0) or died: SIGCHLD and wake wait. */
void signal64_notify_parent(const struct PROCESS64 *child, int job);
/* `leaver` exited: hang up stopped groups it was the last to look after. */
void signal64_orphans(const struct PROCESS64 *leaver);
/* The current process did in the background what `number` (TTIN or TTOU) is
 * for. Caller holds irq-save. -EINTR once its group has been signalled, -EIO
 * if that could not stop it, or 0 if it may write anyway.
 */
int signal64_background(const struct PROCESS64 *process, unsigned int number);
/* A user fault. 0 if a handler will run at the coming user return, otherwise
 * the process is terminated with `status` and 1 is returned.
 */
int signal64_fault(int status, unsigned int number);
/* Remember an interrupted syscall for the coming user return. */
void signal64_interrupted(struct PROCESS64 *process, uint64_t number, uint64_t argument);

/* Syscalls; results are 0, a mask, an ID or a negative errno. */
int64_t signal64_action(uint64_t number, const void *action, void *old);
int64_t signal64_mask(uint64_t how, uint64_t mask);
int64_t signal64_suspend(uint64_t mask);
/* Block `mask` for the time of a wait. After EINTR the return to user mode
 * takes it back, otherwise signal64_mask_end64() does.
 */
void signal64_mask_begin64(uint64_t mask);
void signal64_mask_end64(void);
int64_t signal64_kill(int64_t pid, uint64_t number);
int64_t job64_setpgid(int64_t pid, int64_t pgid);
int64_t job64_getpgid(int64_t pid);
int64_t job64_setsid(void);
int64_t job64_getsid(int64_t pid);
/* Caller holds irq-save: 0, -EINVAL or, without a member in `sid`, -EPERM. */
int job64_check_group(uint64_t pgid, uint32_t sid);

#endif
