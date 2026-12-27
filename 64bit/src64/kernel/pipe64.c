/* Pipes: a bounded byte ring between two OFDs.
 *
 * irq-save protects the ring and the open ends on the single core. Copies run
 * under it at most PIPE64_ATOMIC bytes at a time. Each end is one OFD, shared
 * by every descriptor that dup or fork made of it, so its release means that
 * the last descriptor of that end is gone.
 */
#include <arch/platform64.h>
#include <kstring64.h>
#include <memory64.h>
#include <pipe64.h>
#include <unix_wait64.h>

/* Clear of every filesystem's identities (vfs64.h). */
#define PIPE_IDENTITY64 (1ULL << 60)

static struct PIPE64 pipes64[PIPE64_MAX];

static int64_t pipe_read64(struct UNIX_FILE64 *file, void *buffer, size_t size);
static int64_t pipe_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size);
static int pipe_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info);
static void pipe_release64(struct UNIX_FILE64 *file);
static int pipe_poll64(const struct UNIX_FILE64 *file);
static const struct PROCESS_FILE_OPS64 pipe_ops64 = {
	.read = pipe_read64,
	.write = pipe_write64,
	.stat = pipe_stat64,
	.release = pipe_release64,
	.poll = pipe_poll64,
};

int pipe64_open(struct PIPE64 **result)
{
	static uint64_t serial64;
	struct PIPE64 *pipe = NULL;

	for (size_t i = 0; i < PIPE64_MAX && pipe == NULL; i++) {
		if (!pipes64[i].held[PIPE64_READER] && !pipes64[i].held[PIPE64_WRITER]) {
			pipe = &pipes64[i];
		}
	}
	if (pipe == NULL) { return -23; }
	if (pipe->buffer == NULL) {
		pipe->buffer = (uint8_t *) memman64_alloc_4k(&memman64, PIPE64_CAPACITY);
		if (pipe->buffer == NULL) { return -12; }
	}
	pipe->head = pipe->count = 0;
	for (int end = 0; end < 2; end++) { pipe->open[end] = pipe->held[end] = 1; }
	pipe->identity = PIPE_IDENTITY64 | ++serial64;
	*result = pipe;
	return 0;
}

int pipe64_create(struct UNIX_FILE64 *reader, struct UNIX_FILE64 *writer)
{
	struct PIPE64 *pipe;
	int status = pipe64_open(&pipe);

	if (status != 0) { return status; }
	reader->ops = writer->ops = &pipe_ops64;
	reader->pipe = writer->pipe = pipe;
	return 0;
}

void pipe64_shut(struct PIPE64 *pipe, int end)
{
	pipe->open[end] = 0;
	process64_wake_on64(&pipe->open[!end]);
	process64_wake_on64(&pipe->open[end]);
}

void pipe64_close(struct PIPE64 *pipe, int end)
{
	pipe->held[end] = 0;
	pipe64_shut(pipe, end);
}

int pipe64_wait(const void *channel, uint64_t start, uint64_t ticks)
{
	uint64_t elapsed = unix_ticks64() - start;

	if (ticks != 0 && elapsed >= ticks) { return -11; }
	return process64_wait_time64(channel, ticks != 0 ? ticks - elapsed : 0);
}

/* Blocks only while it has nothing; an empty pipe without a writer is EOF. */
int64_t pipe64_read(struct PIPE64 *pipe, void *buffer, size_t size, unsigned int flags,
	uint64_t ticks)
{
	const uint64_t start = unix_ticks64();
	size_t done = 0;

	while (done < size) {
		uint64_t irq = platform_irq_save64();
		uint32_t skip = flags & PIPE64_PEEK ? (uint32_t) done : 0;
		uint32_t at = (pipe->head + skip) % PIPE64_CAPACITY;
		uint32_t chunk = PIPE64_CAPACITY - at;
		int status = 0;

		if (pipe->count <= skip) {
			if ((done == 0 || (flags & (PIPE64_WAITALL | PIPE64_PEEK)) == PIPE64_WAITALL) &&
				pipe->open[PIPE64_WRITER] && pipe->open[PIPE64_READER]) {
				status = flags & PIPE64_NONBLOCK ? -11 :
					pipe64_wait(&pipe->open[PIPE64_WRITER], start, ticks);
				platform_irq_restore64(irq);
				if (status != 0) { return done != 0 ? (int64_t) done : status; }
				continue;
			}
			platform_irq_restore64(irq);
			break;
		}
		if (chunk > pipe->count - skip) { chunk = pipe->count - skip; }
		if (chunk > size - done) { chunk = (uint32_t) (size - done); }
		if (chunk > PIPE64_ATOMIC) { chunk = PIPE64_ATOMIC; }
		memcpy((uint8_t *) buffer + done, pipe->buffer + at, chunk);
		if (!(flags & PIPE64_PEEK)) {
			pipe->head = (pipe->head + chunk) % PIPE64_CAPACITY;
			pipe->count -= chunk;
			process64_wake_on64(&pipe->open[PIPE64_READER]);
		}
		done += chunk;
		platform_irq_restore64(irq);
	}
	return (int64_t) done;
}

/* Without a reader it is SIGPIPE and, where that does not kill, EPIPE. */
int64_t pipe64_write(struct PIPE64 *pipe, const void *buffer, size_t size,
	unsigned int flags, uint64_t ticks)
{
	const uint64_t start = unix_ticks64();
	const uint32_t needed = size <= PIPE64_ATOMIC ? (uint32_t) size : 1;
	size_t done = 0;

	while (done < size) {
		uint64_t irq = platform_irq_save64();
		uint32_t space = PIPE64_CAPACITY - pipe->count;
		uint32_t tail = (pipe->head + pipe->count) % PIPE64_CAPACITY;
		uint32_t chunk = space, first;
		int status = 0;

		if (!pipe->open[PIPE64_READER] || !pipe->open[PIPE64_WRITER]) {
			if (!(flags & PIPE64_NOSIGNAL)) {
				signal64_send_thread(process64_current_thread(), UNIX64_SIGPIPE);
			}
			status = -32;
		} else if (space < needed) {
			status = flags & PIPE64_NONBLOCK ? -11 :
				pipe64_wait(&pipe->open[PIPE64_READER], start, ticks);
			if (status == 0) {
				platform_irq_restore64(irq);
				continue;
			}
		}
		if (status != 0) {
			platform_irq_restore64(irq);
			return done != 0 ? (int64_t) done : status;
		}
		if (chunk > size - done) { chunk = (uint32_t) (size - done); }
		if (chunk > PIPE64_ATOMIC) { chunk = PIPE64_ATOMIC; }
		first = chunk < PIPE64_CAPACITY - tail ? chunk : PIPE64_CAPACITY - tail;
		memcpy(pipe->buffer + tail, (const uint8_t *) buffer + done, first);
		memcpy(pipe->buffer, (const uint8_t *) buffer + done + first, chunk - first);
		pipe->count += chunk;
		done += chunk;
		process64_wake_on64(&pipe->open[PIPE64_WRITER]);
		platform_irq_restore64(irq);
	}
	return (int64_t) done;
}

static int64_t pipe_read64(struct UNIX_FILE64 *file, void *buffer, size_t size)
{
	return pipe64_read(file->pipe, buffer, size, file->flags & PIPE64_NONBLOCK, 0);
}

static int64_t pipe_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size)
{
	return pipe64_write(file->pipe, buffer, size, file->flags & PIPE64_NONBLOCK, 0);
}

static int pipe_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info)
{
	*info = (struct FILE_INFO64) {
		.identity64 = file->pipe->identity,
		.flags64 = FILE_PIPE64,
	};
	return 0;
}

static void pipe_release64(struct UNIX_FILE64 *file)
{
	pipe64_close(file->pipe,
		file->flags & PROCESS_FILE_WRITE64 ? PIPE64_WRITER : PIPE64_READER);
}

/* Writable means that an atomic write would not wait. */
static int pipe_poll64(const struct UNIX_FILE64 *file)
{
	const struct PIPE64 *pipe = file->pipe;

	if (file->flags & PROCESS_FILE_WRITE64) {
		return (pipe->open[PIPE64_READER] ? 0 : UNIX64_POLLERR) |
			(PIPE64_CAPACITY - pipe->count >= PIPE64_ATOMIC ? UNIX64_POLLOUT : 0);
	}
	return (pipe->open[PIPE64_WRITER] ? 0 : UNIX64_POLLHUP) |
		(pipe->count > 0 ? UNIX64_POLLIN : 0);
}
