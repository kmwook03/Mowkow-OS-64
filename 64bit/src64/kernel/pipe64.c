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

#define PIPE_READER64 0
#define PIPE_WRITER64 1
/* Clear of every filesystem's identities (vfs64.h). */
#define PIPE_IDENTITY64 (1ULL << 60)

struct PIPE64 {
	/* Allocated for the slot's first pipe and kept for the next ones. */
	uint8_t *buffer;
	uint32_t head;
	uint32_t count;
	/* Ends still open; also what the other end's sleepers wait on. */
	int open[2];
	uint64_t identity;
};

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

int pipe64_create(struct UNIX_FILE64 *reader, struct UNIX_FILE64 *writer)
{
	static uint64_t serial64;
	struct PIPE64 *pipe = NULL;

	for (size_t i = 0; i < PIPE64_MAX && pipe == NULL; i++) {
		if (!pipes64[i].open[PIPE_READER64] && !pipes64[i].open[PIPE_WRITER64]) {
			pipe = &pipes64[i];
		}
	}
	if (pipe == NULL) { return -23; }
	if (pipe->buffer == NULL) {
		pipe->buffer = (uint8_t *) memman64_alloc_4k(&memman64, PIPE64_CAPACITY);
		if (pipe->buffer == NULL) { return -12; }
	}
	pipe->head = pipe->count = 0;
	pipe->open[PIPE_READER64] = pipe->open[PIPE_WRITER64] = 1;
	pipe->identity = PIPE_IDENTITY64 | ++serial64;
	reader->ops = writer->ops = &pipe_ops64;
	reader->pipe = writer->pipe = pipe;
	return 0;
}

/* Everything buffered, up to size. Blocks only while the pipe is empty; an
 * empty pipe without a writer is EOF.
 */
static int64_t pipe_read64(struct UNIX_FILE64 *file, void *buffer, size_t size)
{
	struct PIPE64 *pipe = file->pipe;
	size_t done = 0;

	while (done < size) {
		uint64_t irq = platform_irq_save64();
		uint32_t chunk = PIPE64_CAPACITY - pipe->head;
		int status = 0;

		if (pipe->count == 0) {
			if (done == 0 && pipe->open[PIPE_WRITER64]) {
				status = file->flags & PROCESS_FILE_NONBLOCK64 ? -11 :
					process64_wait_on64(&pipe->open[PIPE_WRITER64]);
				platform_irq_restore64(irq);
				if (status != 0) { return status; }
				continue;
			}
			platform_irq_restore64(irq);
			break;
		}
		if (chunk > pipe->count) { chunk = pipe->count; }
		if (chunk > size - done) { chunk = (uint32_t) (size - done); }
		if (chunk > PIPE64_ATOMIC) { chunk = PIPE64_ATOMIC; }
		memcpy((uint8_t *) buffer + done, pipe->buffer + pipe->head, chunk);
		pipe->head = (pipe->head + chunk) % PIPE64_CAPACITY;
		pipe->count -= chunk;
		done += chunk;
		process64_wake_on64(&pipe->open[PIPE_READER64]);
		platform_irq_restore64(irq);
	}
	return (int64_t) done;
}

/* All of it, or what fit before an error. Without a reader it is SIGPIPE and,
 * where that does not kill, EPIPE.
 */
static int64_t pipe_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size)
{
	struct PIPE64 *pipe = file->pipe;
	const uint32_t needed = size <= PIPE64_ATOMIC ? (uint32_t) size : 1;
	size_t done = 0;

	while (done < size) {
		uint64_t irq = platform_irq_save64();
		uint32_t space = PIPE64_CAPACITY - pipe->count;
		uint32_t tail = (pipe->head + pipe->count) % PIPE64_CAPACITY;
		uint32_t chunk = space, first;
		int status = 0;

		if (!pipe->open[PIPE_READER64]) {
			signal64_send_thread(process64_current_thread(), UNIX64_SIGPIPE);
			status = -32;
		} else if (space < needed) {
			status = file->flags & PROCESS_FILE_NONBLOCK64 ? -11 :
				process64_wait_on64(&pipe->open[PIPE_READER64]);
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
		process64_wake_on64(&pipe->open[PIPE_WRITER64]);
		platform_irq_restore64(irq);
	}
	return (int64_t) done;
}

static int pipe_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info)
{
	*info = (struct FILE_INFO64) {
		.identity64 = file->pipe->identity,
		.flags64 = FILE_PIPE64,
	};
	return 0;
}

/* The other end's sleepers see EOF or EPIPE. */
static void pipe_release64(struct UNIX_FILE64 *file)
{
	int end = file->flags & PROCESS_FILE_WRITE64 ? PIPE_WRITER64 : PIPE_READER64;

	file->pipe->open[end] = 0;
	process64_wake_on64(&file->pipe->open[end]);
}

/* Writable means that an atomic write would not wait. */
static int pipe_poll64(const struct UNIX_FILE64 *file)
{
	const struct PIPE64 *pipe = file->pipe;

	if (file->flags & PROCESS_FILE_WRITE64) {
		return (pipe->open[PIPE_READER64] ? 0 : UNIX64_POLLERR) |
			(PIPE64_CAPACITY - pipe->count >= PIPE64_ATOMIC ? UNIX64_POLLOUT : 0);
	}
	return (pipe->open[PIPE_WRITER64] ? 0 : UNIX64_POLLHUP) |
		(pipe->count > 0 ? UNIX64_POLLIN : 0);
}
