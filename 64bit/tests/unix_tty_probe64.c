/* The terminal of a UNIX program as it sees it; tty_regression64.py types. */
#define PROBE64 "tty"
#include "unix_probe64.h"

#ifndef EXEC_LAUNCHER64
static char data64[64];
static volatile int last64;

void signal_restorer64(void);
__asm__ (".text\nsignal_restorer64:\n"
#ifdef __aarch64__
	"mov x8, #0x114\nsvc #0\nbrk #0\n");
#else
	"mov $0x114, %eax\nint $0x80\nud2\n");
#endif

static void handler64(int number) { last64 = number; }

static void act64(unsigned int number, uintptr_t handler, uint32_t flags)
{
	struct UNIX_SIGACTION64 action = {handler, (uintptr_t) signal_restorer64, 0, flags};

	EXPECT64(call64(UNIX64_SYS_SIGACTION, number, (uintptr_t) &action, 0, 0), 0);
}

static int64_t fork64(void) { return call64(UNIX64_SYS_FORK, 0, 0, 0, 0); }

static int64_t control64(uint64_t operation, uintptr_t argument)
{
	return call64(UNIX64_SYS_TTY_CONTROL, 0, operation, argument, 0);
}

static int64_t read64(void)
{
	return call64(UNIX64_SYS_READ, 0, (uintptr_t) data64, sizeof(data64), 0);
}

static void reap64(int64_t pid, unsigned int options, int expected)
{
	int32_t status = -1;

	EXPECT64(call64(UNIX64_SYS_WAITPID, (uintptr_t) pid, (uintptr_t) &status, options, 0), pid);
	EXPECT64(status, expected);
}

/* What was read, with control bytes and other bytes spelled out. */
static void show64(int64_t count)
{
	static const char digits[] = "0123456789abcdef";
	/* Static, as nothing here could clear it. */
	static char text[3 * sizeof(data64) + 10] = "tty: GOT";
	size_t length = 8;

	EXPECT64(count >= 0, 1);
	for (int64_t i = 0; i < count; i++) {
		uint8_t byte = (uint8_t) data64[i];

		text[length++] = ' ';
		text[length++] = digits[byte >> 4];
		text[length++] = digits[byte & 15];
	}
	text[length++] = '\n';
	text[length] = 0;
	message64(text);
}

static void raw64(void)
{
	struct UNIX_TERMIOS64 termios;

	EXPECT64(control64(UNIX64_TTY_GETATTR, (uintptr_t) &termios), 0);
	termios.lflag &= ~(uint32_t) (UNIX64_ICANON | UNIX64_ECHO | UNIX64_ISIG);
	EXPECT64(control64(UNIX64_TTY_SETATTR, (uintptr_t) &termios), 0);
}

/* The parent waits, its child has the keyboard, a line at a time. */
static void lines64(void)
{
	int64_t pid = fork64();

	if (pid == 0) {
		message64("tty: LINE\n");
		show64(read64());
		show64(read64());
		show64(read64());
		stop64(5);
	}
	reap64(pid, 0, 5 << 8);
	pass64("line");
}

static void keys64(void)
{
	raw64();
	message64("tty: RAW\n");
	do { show64(read64()); } while (data64[0] != 'q');
	pass64("raw");
}

/* What a shell does: a job of its own in the foreground, stopped, then ended
 * from the keyboard, while the shell itself ignores both keys.
 */
static void jobs64(void)
{
	int64_t self = call64(UNIX64_SYS_GETPID, 0, 0, 0, 0), job;

	act64(UNIX64_SIGINT, UNIX64_SIG_IGN, 0);
	act64(UNIX64_SIGTSTP, UNIX64_SIG_IGN, 0);
	act64(UNIX64_SIGTTOU, UNIX64_SIG_IGN, 0);
	EXPECT64(control64(UNIX64_TTY_GETPGRP, 0), self);
	EXPECT64(control64(UNIX64_TTY_GETSID, 0), self);
	EXPECT64(control64(UNIX64_TTY_SETPGRP, 99999), -1);
	job = fork64();
	if (job == 0) {
		act64(UNIX64_SIGINT, 0, 0);
		act64(UNIX64_SIGTSTP, 0, 0);
		EXPECT64(call64(UNIX64_SYS_SETPGID, 0, 0, 0, 0), 0);
		/* Reading in the background stops it until it is let in front. */
		(void) read64();
		show64(1);
		for (;;) { (void) read64(); }
	}
	EXPECT64(call64(UNIX64_SYS_SETPGID, (uintptr_t) job, (uintptr_t) job, 0, 0), 0);
	reap64(job, UNIX64_WAIT_UNTRACED, UNIX64_SIGTTIN << 8 | 0x7f);
	EXPECT64(control64(UNIX64_TTY_SETPGRP, (uintptr_t) job), 0);
	EXPECT64(call64(UNIX64_SYS_KILL, (uintptr_t) -job, UNIX64_SIGCONT, 0, 0), 0);
	message64("tty: JOB\n");
	reap64(job, UNIX64_WAIT_UNTRACED, UNIX64_SIGTSTP << 8 | 0x7f);
	EXPECT64(control64(UNIX64_TTY_SETPGRP, (uintptr_t) self), 0);
	message64("tty: STOPPED\n");
	EXPECT64(control64(UNIX64_TTY_SETPGRP, (uintptr_t) job), 0);
	EXPECT64(call64(UNIX64_SYS_KILL, (uintptr_t) -job, UNIX64_SIGCONT, 0, 0), 0);
	reap64(job, 0, UNIX64_SIGINT);
	EXPECT64(control64(UNIX64_TTY_SETPGRP, (uintptr_t) self), 0);
	pass64("jobs");
}

static void size64(void)
{
	struct UNIX_WINSIZE64 before, after;

	act64(UNIX64_SIGWINCH, (uintptr_t) handler64, 0);
	EXPECT64(control64(UNIX64_TTY_GETSIZE, (uintptr_t) &before), 0);
	EXPECT64(before.rows > 1 && before.columns > 1, 1);
	message64("tty: SIZE\n");
	EXPECT64(read64(), -4);
	EXPECT64(last64, UNIX64_SIGWINCH);
	EXPECT64(control64(UNIX64_TTY_GETSIZE, (uintptr_t) &after), 0);
	EXPECT64(after.rows != before.rows && after.columns != before.columns, 1);
	pass64("size");
}

/* A full screen program: finds the screen's size with the cursor, paints one
 * red row of 20 cells for the tool to look at, and waits for a key.
 */
static void screen64(void)
{
	struct UNIX_WINSIZE64 size;
	uint32_t values[2] = {0};
	size_t length = 0, which = 0;

	raw64();
	message64("\033[2J\033[999;999H\033[6n");
	do {
		EXPECT64(call64(UNIX64_SYS_READ, 0, (uintptr_t) &data64[length], 1, 0), 1);
	} while (data64[length++] != 'R' && length < sizeof(data64));
	EXPECT64(data64[0] == 27 && data64[1] == '[', 1);
	for (size_t i = 2; i < length - 1; i++) {
		if (data64[i] == ';') { which = 1; }
		else { values[which] = values[which] * 10 + (uint32_t) (data64[i] - '0'); }
	}
	EXPECT64(control64(UNIX64_TTY_GETSIZE, (uintptr_t) &size), 0);
	EXPECT64(values[0] == size.rows && values[1] == size.columns, 1);
	message64("\033[?25l\033[3;5H\033[41m\033[31;7m--------------------\033[27m"
		"\033[3;5H                    \033[m\033[Htty: SCREEN\n");
	(void) read64();
	message64("\033[31;44m\033[2J");
	pass64("screen");
}

/* Told of the hangup, it still has time to leave a file behind. */
static void hangup64(void)
{
	int64_t fd;

	act64(UNIX64_SIGHUP, (uintptr_t) handler64, 0);
	message64("tty: WAIT\n");
	while (last64 != UNIX64_SIGHUP) { (void) read64(); }
	if (read64() != 0 || call64(UNIX64_SYS_WRITE, 1, (uintptr_t) "x", 1, 0) != -5) { stop64(1); }
	fd = call64(UNIX64_SYS_OPEN, (uintptr_t) "/hangup.out",
		UNIX64_OPEN_WRONLY | UNIX64_OPEN_CREAT, 0, 0);
	stop64(fd >= 0 && call64(UNIX64_SYS_WRITE, (uintptr_t) fd, (uintptr_t) "x", 1, 0) == 1 ?
		6 : 1);
}

void exec_probe_entry64(uintptr_t stack, char **unused)
{
	char **argv = (char **) (stack + sizeof(uint64_t));
	const char *mode = argv[0] != NULL && argv[1] != NULL ? argv[1] : "";

	(void) unused;
	switch (mode[0]) {
	case 'l': lines64(); break;
	case 'r': keys64(); break;
	case 'j': jobs64(); break;
	case 's': size64(); break;
	case 'e': screen64(); break;
	case 'h': hangup64(); break;
	case 'c':
		EXPECT64(call64(UNIX64_SYS_OPEN, (uintptr_t) "/hangup.out", 0, 0, 0), 3);
		pass64("check");
		break;
	case 'i':
		/* Deaf to the hangup, it ends with its window all the same. */
		act64(UNIX64_SIGHUP, UNIX64_SIG_IGN, 0);
		message64("tty: WAIT\n");
		for (;;) { __asm__ volatile ("" ::: "memory"); }
	default:
		message64("tty: WAIT\n");
		for (;;) { (void) read64(); }
	}
}
#endif
