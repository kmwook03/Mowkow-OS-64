/* Master side of pseudoterminals. irq-save protects the output ring. */
#include <arch/platform64.h>
#include <kstring64.h>
#include <memory64.h>
#include <pty64.h>

static int64_t master_read64(struct UNIX_FILE64 *file, void *buffer, size_t size);
static int64_t master_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size);
static int master_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info);
static void master_release64(struct UNIX_FILE64 *file);
static int master_poll64(const struct UNIX_FILE64 *file);
const struct PROCESS_FILE_OPS64 pty_ops64 = {
	.read = master_read64,
	.write = master_write64,
	.stat = master_stat64,
	.release = master_release64,
	.poll = master_poll64,
};

int pty64_open_master(struct UNIX_FILE64 *file)
{
	struct TTY64 *tty = tty64_create(0, 0);

	if (tty == NULL) { return -11; }
	if (tty->output == NULL) {
		tty->output = (uint8_t *) memman64_alloc_4k(&memman64, PTY64_OUTPUT);
		if (tty->output == NULL) {
			tty64_put(tty);
			return -12;
		}
	}
	/* The opener's, for others to write to only through the group. */
	vfs_attr_new64(&tty->attr, &(struct VFS_ATTR64) {0}, UNIX64_S_IFCHR | 0620);
	tty->pseudo = 1;
	file->ops = &pty_ops64;
	file->tty = tty;
	return 0;
}

int pty64_open(struct UNIX_FILE64 *file, uint32_t number)
{
	struct TTY64 *tty = tty64_pseudo(number);

	if (tty == NULL) { return -2; }
	tty64_stream(file, tty);
	return 0;
}

int pty64_room(const struct TTY64 *tty)
{
	/* A chunk may double, and an echo should still find some place. */
	return !tty->pseudo || PTY64_OUTPUT - tty->out_count >= 4 * TTY64_CHUNK;
}

void pty64_output(struct TTY64 *tty, const char *bytes, size_t size)
{
	uint64_t irq = platform_irq_save64();

	if (size <= PTY64_OUTPUT - tty->out_count) {
		for (size_t i = 0; i < size; i++) {
			tty->output[(tty->out_head + tty->out_count++) % PTY64_OUTPUT] = (uint8_t) bytes[i];
		}
		process64_wake_on64(&tty->out_count);
	}
	platform_irq_restore64(irq);
}

/* The programs' side was open and is no more. */
static int deserted64(const struct TTY64 *tty) { return tty->opened && tty->streams == 0; }

/* What there is; EIO once it is read and no program has the terminal open. */
static int64_t master_read64(struct UNIX_FILE64 *file, void *buffer, size_t size)
{
	struct TTY64 *tty = file->tty;

	for (;;) {
		uint64_t irq = platform_irq_save64();
		int64_t result = 0;

		while ((size_t) result < size && tty->out_count > 0) {
			((uint8_t *) buffer)[result++] = tty->output[tty->out_head];
			tty->out_head = (tty->out_head + 1) % PTY64_OUTPUT;
			tty->out_count--;
		}
		if (result > 0) {
			process64_wake_on64(&tty->out_head);
		} else {
			result = deserted64(tty) ? -5 : file->flags & PROCESS_FILE_NONBLOCK64 ? -11 :
				process64_wait_on64(&tty->out_count);
		}
		platform_irq_restore64(irq);
		if (result != 0) { return result; }
	}
}

/* Typing. Waits while programs have a full queue to read; a single line longer
 * than the queue loses its end instead, since no program can read it yet.
 */
static int64_t master_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size)
{
	struct TTY64 *tty = file->tty;
	size_t done = 0;

	while (done < size) {
		uint64_t irq = platform_irq_save64();
		int full = tty64_input_full(tty), status = 0;
		int locked = !full && tty64_try_lock(tty);

		if (!locked) {
			status = full && (file->flags & PROCESS_FILE_NONBLOCK64) ? -11 :
				process64_wait_on64(full ? &tty->head : (const void *) &tty->busy);
		}
		platform_irq_restore64(irq);
		if (status != 0) { return done != 0 ? (int64_t) done : status; }
		if (!locked) { continue; }
		do {
			tty64_input(tty, (const char *) buffer + done++, 1);
		} while (done < size && !tty64_input_full(tty));
		tty64_unlock(tty);
	}
	return (int64_t) done;
}

static int master_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info)
{
	*info = (struct FILE_INFO64) {
		.identity64 = file->node->identity,
		.flags64 = FILE_DEVICE64,
	};
	return 0;
}

static void master_release64(struct UNIX_FILE64 *file)
{
	tty64_hangup(file->tty);
	tty64_put(file->tty);
}

static int master_poll64(const struct UNIX_FILE64 *file)
{
	const struct TTY64 *tty = file->tty;

	return (tty->out_count > 0 ? UNIX64_POLLIN : 0) | (deserted64(tty) ? UNIX64_POLLHUP : 0) |
		(tty64_input_full(tty) ? 0 : UNIX64_POLLOUT);
}
