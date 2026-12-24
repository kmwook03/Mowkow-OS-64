#ifndef MOWKOW64_PIPE64_H
#define MOWKOW64_PIPE64_H

#include <process_file64.h>

#define PIPE64_MAX 96
#define PIPE64_CAPACITY 65536U
/* Writes up to this size are never interleaved or split. */
#define PIPE64_ATOMIC 4096U

#define PIPE64_READER 0
#define PIPE64_WRITER 1

/* For one read or write, beside an OFD's own status bits. */
#define PIPE64_NONBLOCK PROCESS_FILE_NONBLOCK64
#define PIPE64_PEEK 0x100U       /* leave the bytes there */
#define PIPE64_WAITALL 0x200U    /* a short read only at the end or an error */
#define PIPE64_NOSIGNAL 0x400U   /* EPIPE without SIGPIPE */

/* A byte ring with two ends; also one direction of a socket. irq-save guards
 * all of it.
 */
struct PIPE64 {
	/* Allocated for the slot's first pipe and kept for the next ones. */
	uint8_t *buffer;
	uint32_t head;
	uint32_t count;
	/* Ends that still work; also what the other end's sleepers wait on. */
	int open[2];
	/* Ends that somebody will still close; the slot is free without any. */
	int held[2];
	uint64_t identity;
};

/* Turn two reserved OFDs into the ends of a new pipe. Caller holds irq-save;
 * never sleeps. Returns 0, -ENFILE without a free pipe or -ENOMEM without a
 * buffer, leaving both OFDs unchanged.
 */
int pipe64_create(struct UNIX_FILE64 *reader, struct UNIX_FILE64 *writer);
/* The same without OFDs: the caller closes both ends in the end. */
int pipe64_open(struct PIPE64 **pipe);
/* An end stops working: the sleepers of both see EOF or EPIPE. Its owner may
 * still use it until pipe64_close(), which comes once. IRQ-safe.
 */
void pipe64_shut(struct PIPE64 *pipe, int end);
void pipe64_close(struct PIPE64 *pipe, int end);
/* Task context; flags are PIPE64_* and ticks limits a wait unless 0 (EAGAIN).
 * Read gives what is there, 0 at the end; write all of it or what fit before
 * an error.
 */
int64_t pipe64_read(struct PIPE64 *pipe, void *buffer, size_t size, unsigned int flags,
	uint64_t ticks);
int64_t pipe64_write(struct PIPE64 *pipe, const void *buffer, size_t size,
	unsigned int flags, uint64_t ticks);
/* process64_wait_time64() for what is left of `ticks` since `start`, -EAGAIN
 * when nothing is; 0 has no limit.
 */
int pipe64_wait(const void *channel, uint64_t start, uint64_t ticks);

#endif
