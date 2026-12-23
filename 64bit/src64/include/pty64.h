#ifndef MOWKOW64_PTY64_H
#define MOWKOW64_PTY64_H

#include <tty64.h>

/* What programs wrote and the master has not read yet. */
#define PTY64_OUTPUT 4096U

/* Pseudoterminals: a TTY64 whose front end is a program, through an OFD called
 * the master. The master's reference and TTY64's `pseudo` make one; its number
 * in /dev/pts is the terminal's slot. Closing the master hangs it up.
 */
extern const struct PROCESS_FILE_OPS64 pty_ops64;

/* Make a reserved OFD the master of a new terminal, or a stream of terminal
 * `number`. Task context. Return 0, or -EAGAIN when all terminals are in use,
 * -ENOMEM, or -ENOENT, leaving the OFD unchanged.
 */
int pty64_open_master(struct UNIX_FILE64 *file);
int pty64_open(struct UNIX_FILE64 *file, uint32_t number);
/* Whether one more chunk of output fits; true for other terminals. */
int pty64_room(const struct TTY64 *tty);
/* Output for the master, by the terminal's output owner. A writer has looked for
 * room; an echo that does not fit is dropped, as nobody reads the output.
 */
void pty64_output(struct TTY64 *tty, const char *bytes, size_t size);

#endif
