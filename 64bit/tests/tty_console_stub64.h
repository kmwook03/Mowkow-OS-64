/* A console that takes no part in the terminals a fixture creates. */
#ifndef MOWKOW64_TTY_CONSOLE_STUB64_H
#define MOWKOW64_TTY_CONSOLE_STUB64_H

#include <tty64.h>

static struct TTY64 *attached_tty64;

void console64_tty_attach(struct CONSOLE64 *con, struct TTY64 *tty)
{
	if (con != NULL && tty != NULL) { attached_tty64 = tty; }
}
void console64_tty_detach(struct CONSOLE64 *con)
{
	if (con != NULL && attached_tty64 != NULL) { tty64_hangup(attached_tty64); }
	attached_tty64 = NULL;
}
int console64_tty_lease(struct CONSOLE64 *con) { (void) con; return 1; }
void console64_tty_release(struct CONSOLE64 *con) { (void) con; }
int console64_tty_next_key(struct CONSOLE64 *con, uint16_t *key)
{
	(void) con; (void) key;
	return 0;
}
void console64_tty_key(struct CONSOLE64 *con, struct TTY64 *tty, uint16_t key)
{
	(void) con; (void) tty; (void) key;
}
void console64_tty_write(struct CONSOLE64 *con, struct TTY64 *tty, const char *bytes,
	size_t size)
{
	(void) con; (void) tty; (void) bytes; (void) size;
}

#endif
