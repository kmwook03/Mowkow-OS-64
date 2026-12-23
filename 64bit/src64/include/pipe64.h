#ifndef MOWKOW64_PIPE64_H
#define MOWKOW64_PIPE64_H

#include <process_file64.h>

#define PIPE64_MAX 32
#define PIPE64_CAPACITY 65536U
/* Writes up to this size are never interleaved or split. */
#define PIPE64_ATOMIC 4096U

/* Turn two reserved OFDs into the ends of a new pipe. Caller holds irq-save;
 * never sleeps. Returns 0, -ENFILE without a free pipe or -ENOMEM without a
 * buffer, leaving both OFDs unchanged.
 */
int pipe64_create(struct UNIX_FILE64 *reader, struct UNIX_FILE64 *writer);

#endif
