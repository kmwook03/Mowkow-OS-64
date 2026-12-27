#include "terminal64.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <termios.h>
#include <unistd.h>

static struct termios original64;
static bool active64;

static int output64(const char *bytes, size_t size)
{
	while (size) {
		ssize_t n = write(STDOUT_FILENO, bytes, size);

		if (n < 0 && errno == EINTR) { continue; }
		if (n < 0) { return -1; }
		if (!n || (size_t) n > size) { errno = EIO; return -1; }
		bytes += n;
		size -= (size_t) n;
	}
	return 0;
}

int nano_terminal_size64(unsigned int *rows, unsigned int *cols)
{
	struct winsize size;

	if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) < 0) { return -1; }
	if (!size.ws_row || !size.ws_col) { errno = EINVAL; return -1; }
	*rows = size.ws_row;
	*cols = size.ws_col;
	return 0;
}

int nano_terminal_raw64(void)
{
	struct termios mode;

	if (active64) { return 0; }
	if (!isatty(STDOUT_FILENO) || tcgetattr(STDIN_FILENO, &original64) < 0) { return -1; }
	mode = original64;
	mode.c_iflag = 0;
	mode.c_oflag = 0;
	mode.c_lflag = 0;
	mode.c_cc[VMIN] = 1;
	mode.c_cc[VTIME] = 0;
	if (tcsetattr(STDIN_FILENO, TCSANOW, &mode) < 0) { return -1; }
	active64 = true;
	return 0;
}

int nano_terminal_end64(void)
{
	static const char reset[] = "\033[0m\033[?25h\033[2J\033[H";

	if (!active64) { return 0; }
	/* A failed display must not leave stdin in raw mode. */
	int result = output64(reset, sizeof(reset) - 1);
	int saved = errno;

	while (tcsetattr(STDIN_FILENO, TCSANOW, &original64) < 0) {
		if (errno != EINTR) { return -1; }
	}
	active64 = false;
	errno = saved;
	return result;
}

int nano_terminal_input64(bool nonblocking, volatile sig_atomic_t *resized)
{
	static unsigned char bytes[256];
	static size_t at, end;
	sigset_t block, previous;
	fd_set input;
	int result, saved;

	/* Drain a bounded burst into nano's own escape/UTF-8 decoder. Leave
	 * the descriptor flags alone: the shell shares the open description.
	 */
	if (at < end) { return bytes[at++]; }
	if (nonblocking) { errno = EAGAIN; return -1; }
	sigemptyset(&block);
	sigaddset(&block, SIGWINCH);
	if (sigprocmask(SIG_BLOCK, &block, &previous) < 0) { return -1; }
	/* Atomically unblock SIGWINCH when sleeping, so a resize between
	 * checking the flag and waiting cannot require a key to wake us.
	 */
	do {
		FD_ZERO(&input);
		FD_SET(STDIN_FILENO, &input);
		if (*resized) { errno = EINTR; result = -1; break; }
		result = pselect(1, &input, NULL, NULL, NULL, &previous);
	} while (result < 0 && errno == EINTR && !*resized);
	saved = errno;
	if (sigprocmask(SIG_SETMASK, &previous, NULL) < 0) { return -1; }
	if (result < 0) { errno = saved; return -1; }
	if (*resized) { errno = EINTR; return -1; }
	ssize_t count = read(STDIN_FILENO, bytes, sizeof(bytes));

	if (count < 0) { return -1; }
	if (!count) { errno = EIO; return -1; }
	at = 0;
	end = (size_t) count;
	if (*resized) { errno = EINTR; return -1; }
	return bytes[at++];
}

int nano_terminal_move64(int row, int col)
{
	char text[32];

	if (row < 0 || col < 0 || row >= 65535 || col >= 65535) {
		errno = EINVAL;
		return -1;
	}
	int n = snprintf(text, sizeof(text), "\033[%d;%dH", row + 1, col + 1);

	if (n < 0 || (size_t) n >= sizeof(text)) { errno = EOVERFLOW; return -1; }
	return output64(text, (size_t) n);
}

int nano_terminal_cursor64(int visible)
{
	return output64(visible ? "\033[?25h" : "\033[?25l", 6);
}

int nano_terminal_draw64(int row, int col, bool reverse, bool bright,
	const char *bytes, size_t size)
{
	const char *style = reverse ? "\033[0;7m" : bright ? "\033[0;97m" : "\033[0m";

	if (nano_terminal_move64(row, col) < 0 || output64(style, strlen(style)) < 0) {
		return -1;
	}
	return output64(bytes, size);
}
