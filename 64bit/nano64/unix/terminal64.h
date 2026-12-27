#ifndef MOWKOW64_NANO_UNIX_TERMINAL64_H
#define MOWKOW64_NANO_UNIX_TERMINAL64_H

#include <stdbool.h>
#include <signal.h>
#include <stddef.h>

/* One terminal per editor. Operations follow libc's -1/errno convention.
 * Input returns an unsigned byte or -1, including EAGAIN after a burst.
 */
int nano_terminal_size64(unsigned int *rows, unsigned int *cols);
int nano_terminal_raw64(void);
int nano_terminal_end64(void);
int nano_terminal_input64(bool nonblocking, volatile sig_atomic_t *resized);
int nano_terminal_move64(int row, int col);
int nano_terminal_cursor64(int visible);
int nano_terminal_draw64(int row, int col, bool reverse, bool bright,
	const char *bytes, size_t size);

#endif
