#include "terminal64.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <unistd.h>

static volatile sig_atomic_t resized64;

static void resize64(int number)
{
	(void) number;
	resized64 = 1;
}

int main(void)
{
	struct sigaction action = { .sa_handler = resize64 };
	unsigned int rows, cols;
	static const unsigned char keys[] = "글\033[A\023\r";

	alarm(5);
	assert(sigaction(SIGWINCH, &action, NULL) == 0);
	assert(nano_terminal_size64(&rows, &cols) == 0 && rows == 24 && cols == 80);
	assert(nano_terminal_raw64() == 0 && nano_terminal_raw64() == 0);
	assert(nano_terminal_cursor64(0) == 0);
	assert(nano_terminal_draw64(1, 3, true, false, "한글", 6) == 0);
	assert(nano_terminal_move64(-1, 0) == -1 && errno == EINVAL);
	fputs("raw\n", stderr);
	assert(nano_terminal_input64(false, &resized64) == -1 && errno == EINTR);
	assert(resized64);
	resized64 = 0;
	fputs("resize\n", stderr);
	for (size_t i = 0; i < sizeof(keys) - 1; i++) {
		int byte = nano_terminal_input64(true, &resized64);

		if (byte < 0 && errno == EAGAIN) { byte = nano_terminal_input64(false, &resized64); }
		assert(byte == keys[i]);
	}
	assert(nano_terminal_input64(true, &resized64) == -1 && errno == EAGAIN);
	assert(nano_terminal_end64() == 0 && nano_terminal_end64() == 0);
	return 0;
}
