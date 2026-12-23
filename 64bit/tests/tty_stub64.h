/* The terminal layer as console fixtures see it: calls are only recorded. */
#ifndef MOWKOW64_TTY_STUB64_H
#define MOWKOW64_TTY_STUB64_H

#include <tty64.h>
#include <unix_wait64.h>

static uint64_t tty_now64;
static uint32_t tty_hangups64, tty_rows64, tty_columns64;

uint64_t unix_ticks64(void) { return tty_now64; }
void tty64_hangup(struct TTY64 *tty) { (void) tty; tty_hangups64++; }
void tty64_resize(struct TTY64 *tty, uint32_t rows, uint32_t columns)
{
	(void) tty;
	tty_rows64 = rows;
	tty_columns64 = columns;
}
void console64_tty_pump(struct CONSOLE64 *con) { (void) con; }

#endif
