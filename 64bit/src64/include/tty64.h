#ifndef MOWKOW64_TTY64_H
#define MOWKOW64_TTY64_H

#include <process_file64.h>
#include <stddef.h>
#include <stdint.h>
#include <uapi/unix64.h>
#include <vfs64.h>

/* Input entries, a line being edited included; one is kept for its end. */
#define TTY64_INPUT 1024
#define TTY64_MAX 16
/* Bytes of output handled at a time. */
#define TTY64_CHUNK 256

/* A terminal of UNIX programs: line discipline, settings and job control. A
 * front end shows its output and feeds its input: a console window, or a
 * program holding a pseudoterminal's master (pty64.h).
 * irq-save protects every field but termios bytes read for echo. Legacy
 * programs keep using their console directly.
 */
struct TTY64 {
	/* OFDs, the attached console and an output owner. */
	uint32_t references;
	/* OFDs of programs, and whether there ever was one. */
	uint32_t streams;
	int opened;
	struct UNIX_TERMIOS64 termios;
	uint16_t rows, columns;
	/* Session it controls and its foreground group; 0 is none. */
	uint32_t session, foreground;
	/* Gone for good: reads are EOF, writes EIO. */
	int hung;
	int flow_stopped;
	/* Output and echo have one owner at a time, who never sleeps; it takes
	 * the keys that arrive meanwhile. Writers sleep on this field.
	 */
	int busy;
	/* Attached console, and the one the owner holds a render lease on. */
	struct CONSOLE64 *console, *leased;
	/* Ring of bytes, or TTY_END64 for an EOF typed in a line. The first
	 * `ready` entries may be read. Readers sleep on `ready`.
	 */
	uint32_t head, count, ready;
	uint64_t last_input;
	uint16_t input[TTY64_INPUT];
	/* Pseudoterminals: output for the master. It sleeps on `out_count` to
	 * read and on `head` to type; writers sleep on `out_head`. The slot keeps
	 * the buffer once allocated.
	 */
	int pseudo;
	/* Of its name in /dev/pts, under irq-save. */
	struct VFS_ATTR64 attr;
	uint8_t *output;
	uint32_t out_head, out_count;
};

extern const struct PROCESS_FILE_OPS64 tty_ops64;

/* A terminal with default settings for a session and its first group, with one
 * reference, or NULL when all are in use. tty64_put() drops a reference.
 */
struct TTY64 *tty64_create(uint32_t session, uint32_t foreground);
void tty64_put(struct TTY64 *tty);
/* The current process's controlling terminal with a new reference, or NULL. */
struct TTY64 *tty64_controlling(void);
/* A pseudoterminal and its number. Lookup returns a new reference, or NULL when
 * there is none or it has hung up.
 */
struct TTY64 *tty64_pseudo(uint32_t number);
uint32_t tty64_number(const struct TTY64 *tty);
/* Make a reserved OFD a stream of `tty`, which takes over a reference. */
void tty64_stream(struct UNIX_FILE64 *file, struct TTY64 *tty);
/* Output ownership without waiting. Unlock first handles queued keys. */
int tty64_try_lock(struct TTY64 *tty);
void tty64_unlock(struct TTY64 *tty);
/* Typed bytes; the caller owns the output, which echoes them. */
void tty64_input(struct TTY64 *tty, const char *bytes, size_t size);
/* Whether typing should wait for a program that can read. */
int tty64_input_full(const struct TTY64 *tty);
/* SIGHUP and SIGCONT to the session leader's and the foreground group. */
void tty64_hangup(struct TTY64 *tty);
/* A session leader ends: its pseudoterminal is free for another session, and the
 * foreground group gets SIGHUP. A console's program hangs it up itself. Caller
 * holds irq-save.
 */
void tty64_session_end(const struct PROCESS64 *leader);
/* SIGWINCH to the foreground group when the size changes. */
void tty64_resize(struct TTY64 *tty, uint32_t rows, uint32_t columns);
/* UNIX64_SYS_TTY_CONTROL on an open descriptor; ENOTTY for other files. */
int64_t tty64_control(const struct PROCESS64_FILE *file, uint64_t operation,
	uint64_t argument, uint64_t when);

/* Console front end (console_tty64.c). Attach and detach run on the console
 * task, at its first UNIX exec and exit; detach hangs the terminal up and hands the
 * window back clean. NULL arguments do nothing.
 */
void console64_tty_attach(struct CONSOLE64 *con, struct TTY64 *tty);
void console64_tty_detach(struct CONSOLE64 *con);
/* Handle queued keys now unless an output owner will. Task context. */
void console64_tty_pump(struct CONSOLE64 *con);
/* For the output owner: render lease, next queued key, its bytes, output. */
int console64_tty_lease(struct CONSOLE64 *con);
void console64_tty_release(struct CONSOLE64 *con);
int console64_tty_next_key(struct CONSOLE64 *con, uint16_t *key);
void console64_tty_key(struct CONSOLE64 *con, struct TTY64 *tty, uint16_t key);
void console64_tty_write(struct CONSOLE64 *con, struct TTY64 *tty, const char *bytes,
	size_t size);

#endif
