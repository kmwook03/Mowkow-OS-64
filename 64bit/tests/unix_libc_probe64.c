/* Real mlibc fixture: no replacement entry, allocator, stdio, TLS or errno. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <mowkow/syscall64.h>
#include <netdb.h>
#include <setjmp.h>
#include <poll.h>
#include <pty.h>
#include <pwd.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <time.h>
#include <termios.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static _Thread_local volatile unsigned int initialized = 0x12345678;
static _Thread_local volatile unsigned int zeroed;
static int constructor_ran;
static int identifier;

static void __attribute__((constructor)) initialize(void)
{
	constructor_ran = initialized == 0x12345678 && zeroed == 0;
}

static void finished(void) { printf("libc %d: ATEXIT\n", identifier); }

static void __attribute__((destructor)) finalize(void)
{
	static const char marker[] = "libc: DTOR\n";

	(void) write(1, marker, sizeof(marker) - 1);
}

static void require(int condition, int line)
{
	if (condition) { return; }
	fprintf(stderr, "libc: FAIL %d errno %d\n", line, errno);
	exit(1);
}
#define REQUIRE(condition) require(!!(condition), __LINE__)

void signal_restorer64(void);
static volatile int signal_count64;
static volatile unsigned int private_data64 = 71;

static void fp_control64(int dirty, int check)
{
#ifdef __aarch64__
	uint64_t value;

	if (check) {
		__asm__ volatile ("mrs %0, fpcr" : "=r" (value));
		REQUIRE(value == (dirty ? 0x400000U : 0));
	} else {
		value = dirty ? 0x400000U : 0;
		__asm__ volatile ("msr fpcr, %0" :: "r" (value));
	}
#else
	uint32_t sse = dirty ? 0x5f80 : 0x1f80;
	uint16_t x87 = dirty ? 0x0b7f : 0x037f;

	if (check) {
		__asm__ volatile ("stmxcsr %0; fnstcw %1" : "=m" (sse), "=m" (x87));
		REQUIRE((sse & ~0x3fU) == (dirty ? 0x5f80U : 0x1f80U));
		REQUIRE(x87 == (dirty ? 0x0b7fU : 0x037fU));
	} else { __asm__ volatile ("ldmxcsr %0; fldcw %1" :: "m" (sse), "m" (x87)); }
#endif
}

static void signal_handler64(int number)
{
	REQUIRE(number == 32);
	REQUIRE(unix64_syscall6(UNIX64_SYS_SIGNAL_RAISE, 0, 0, 0, 0, 0, 0) == -EBUSY);
	REQUIRE(unix64_syscall6(UNIX64_SYS_SIGNAL_RETURN, 0, 0, 0, 0, 0, 0) == -EINVAL);
	fp_control64(0, 0);
	signal_count64++;
}

static sigjmp_buf jump64;
static volatile sig_atomic_t caught64;
static void catch64(int number) { caught64 = number; }
static void escape64(int number) { siglongjmp(jump64, number); }

static void posix_signals64(void)
{
	struct sigaction action = {.sa_handler = catch64, .sa_flags = SA_RESTART}, old;
	sigset_t set, before;
	int status;

	sigemptyset(&action.sa_mask);
	REQUIRE(sigaction(SIGUSR1, &action, NULL) == 0);
	REQUIRE(sigaction(SIGUSR1, NULL, &old) == 0 && old.sa_handler == catch64);
	REQUIRE(old.sa_flags == SA_RESTART);
	REQUIRE(sigaction(SIGKILL, &action, NULL) == -1 && errno == EINVAL);
	REQUIRE(raise(SIGUSR1) == 0 && caught64 == SIGUSR1);
	sigemptyset(&set); sigaddset(&set, SIGUSR1);
	REQUIRE(sigprocmask(SIG_BLOCK, &set, &before) == 0 && !sigismember(&before, SIGUSR1));
	caught64 = 0;
	REQUIRE(kill(getpid(), SIGUSR1) == 0 && caught64 == 0);
	REQUIRE(sigpending(&set) == 0 && sigismember(&set, SIGUSR1));
	REQUIRE(sigsuspend(&before) == -1 && errno == EINTR && caught64 == SIGUSR1);
	REQUIRE(sigprocmask(SIG_SETMASK, &before, NULL) == 0);
	/* More escapes than the kernel keeps frames for. */
	REQUIRE(signal(SIGINT, escape64) == SIG_DFL);
	for (volatile int round = 0; round < 20; round++) {
		if (sigsetjmp(jump64, 1) == 0) { raise(SIGINT); REQUIRE(0); }
	}
	REQUIRE(signal(SIGINT, SIG_DFL) == escape64);
	pid_t child = fork();

	if (child == 0) {
		if (setpgid(0, 0) != 0 || getpgrp() != getpid()) { _exit(1); }
		sigemptyset(&set); sigaddset(&set, SIGUSR1);
		(void) sigprocmask(SIG_BLOCK, &set, NULL);
		(void) raise(SIGSTOP);
		/* Its death would hide that it continued. */
		(void) sigsuspend(&before);
		abort();
	}
	REQUIRE(waitpid(child, &status, WUNTRACED) == child);
	REQUIRE(WIFSTOPPED(status) && WSTOPSIG(status) == SIGSTOP);
	REQUIRE(killpg(child, SIGCONT) == 0);
	REQUIRE(waitpid(child, &status, WCONTINUED) == child && WIFCONTINUED(status));
	REQUIRE(kill(child, SIGUSR1) == 0);
	REQUIRE(waitpid(child, &status, 0) == child);
	REQUIRE(WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
	REQUIRE(getsid(0) == getpid() && kill(child, 0) == -1 && errno == ESRCH);
	printf("libc %d: SIGNAL PASS\n", identifier);
}

static void terminal64(void)
{
	struct termios mode, raw;
	struct winsize size;
	char name[16], byte;

	REQUIRE(tcgetattr(0, &mode) == 0 && (mode.c_lflag & (ICANON | ECHO | ISIG)) ==
		(ICANON | ECHO | ISIG) && mode.c_cc[VINTR] == 3 && mode.c_cc[VMIN] == 1);
	REQUIRE(cfgetospeed(&mode) == B38400);
	raw = mode;
	cfmakeraw(&raw);
	raw.c_cc[VMIN] = 0;
	REQUIRE(tcsetattr(0, TCSAFLUSH, &raw) == 0 && read(0, &byte, 1) == 0);
	REQUIRE(tcgetattr(1, &raw) == 0 && !(raw.c_lflag & ICANON) && !(raw.c_oflag & OPOST));
	REQUIRE(tcsetattr(0, TCSADRAIN, &mode) == 0 && tcdrain(1) == 0 && tcflush(0, TCIFLUSH) == 0);
	REQUIRE(tcflow(1, TCOOFF) == 0 && tcflow(1, TCOON) == 0);
	REQUIRE(tcsetattr(0, 7, &mode) == -1 && errno == EINVAL);
	REQUIRE(ioctl(1, TIOCGWINSZ, &size) == 0 && size.ws_row > 1 && size.ws_col > 1);
	REQUIRE(tcgetpgrp(0) == getpgrp() && tcgetsid(0) == getsid(0));
	REQUIRE(tcsetpgrp(0, getpgrp()) == 0 && tcsetpgrp(0, 99999) == -1 && errno == EPERM);
	REQUIRE(ttyname_r(0, name, sizeof(name)) == 0 && strcmp(name, "/dev/tty") == 0);
	REQUIRE(ttyname_r(0, name, 4) == ERANGE);
	int fd = open("/dev/null", O_RDONLY);

	REQUIRE(tcgetattr(fd, &mode) == -1 && errno == ENOTTY);
	REQUIRE(tcgetpgrp(fd) == -1 && errno == ENOTTY && close(fd) == 0);
	printf("libc %d: TTY PASS\n", identifier);
}

/* What the terminal shows, up to and with `end`. */
static void shows64(int master, const char *end)
{
	char text[256];
	size_t length = 0, size = strlen(end);

	do {
		REQUIRE(length < sizeof(text) && read(master, &text[length++], 1) == 1);
	} while (length < size || memcmp(&text[length - size], end, size) != 0);
}

static void pseudo64(void)
{
	struct winsize size = {.ws_row = 7, .ws_col = 30};
	struct sigaction action = {.sa_handler = catch64};
	char name[32], own[32];
	int master, slave, status;
	pid_t child;

	(void) fflush(stdout);
	child = forkpty(&master, name, NULL, &size);
	if (child == 0) {
		sigset_t set, none;

		sigemptyset(&action.sa_mask); sigemptyset(&none);
		sigemptyset(&set); sigaddset(&set, SIGWINCH);
		(void) sigprocmask(SIG_BLOCK, &set, NULL);
		(void) sigaction(SIGWINCH, &action, NULL);
		if (ttyname_r(0, own, sizeof(own)) != 0 || strcmp(own, name) != 0) { _exit(1); }
		if (tcgetpgrp(0) != getpid() || tcgetsid(2) != getpid()) { _exit(2); }
		if (ioctl(0, TIOCGWINSZ, &size) != 0 || size.ws_col != 30) { _exit(3); }
		slave = open("/dev/tty", O_RDWR | O_NOCTTY);
		if (write(slave, "ready\n", 6) != 6 || close(slave) != 0) { _exit(4); }
		(void) sigsuspend(&none);
		if (ioctl(0, TIOCGWINSZ, &size) != 0 || size.ws_row != 8) { _exit(5); }
		if (fgets(own, sizeof(own), stdin) == NULL || printf("<%s>", own) < 0) { _exit(6); }
		(void) fflush(stdout);
		for (;;) { (void) pause(); }
	}
	REQUIRE(child > 0 && strncmp(name, "/dev/pts/", 9) == 0 && isatty(master));
	REQUIRE(strcmp(ptsname(master), name) == 0 && ptsname_r(master, own, 5) == ERANGE);
	shows64(master, "ready\r\n");
	REQUIRE(tcgetpgrp(master) == child);
	size.ws_row = 8;
	REQUIRE(ioctl(master, TIOCSWINSZ, &size) == 0 && write(master, "한\n", 4) == 4);
	shows64(master, "한\r\n");
	shows64(master, "<한\r\n>");
	REQUIRE(close(master) == 0 && waitpid(child, &status, 0) == child);
	REQUIRE(WIFSIGNALED(status) && WTERMSIG(status) == SIGHUP);

	master = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
	REQUIRE(master >= 0 && grantpt(master) == 0 && unlockpt(master) == 0);
	REQUIRE(unlockpt(1) == -1 && errno == EINVAL && ptsname(1) == NULL && errno == ENOTTY);
	slave = open(ptsname(master), O_RDWR);
	/* This session has its terminal already. */
	REQUIRE(slave >= 0 && ioctl(slave, TIOCSCTTY, 0) == -1 && errno == EPERM);
	REQUIRE(ioctl(slave, TIOCNOTTY) == -1 && errno == ENOTTY);
	REQUIRE(tcgetpgrp(slave) == -1 && errno == ENOTTY && close(slave) == 0);
	REQUIRE(read(master, own, 1) == -1 && errno == EIO && close(master) == 0);
	printf("libc %d: PTY PASS\n", identifier);
}

static int64_t elapsed64(const struct timespec *start)
{
	struct timespec now;

	REQUIRE(clock_gettime(CLOCK_MONOTONIC, &now) == 0);
	return (now.tv_sec - start->tv_sec) * 1000 + (now.tv_nsec - start->tv_nsec) / 1000000;
}

static void clocks64(void)
{
	const struct itimerval often = {{0, 20000}, {0, 50000}}, off = {{0, 0}, {0, 0}};
	struct sigaction action = {.sa_handler = catch64};
	struct timespec resolution, start;
	struct timeval now;
	struct itimerval left;
	int status;
	pid_t child;

	/* The host compares this with its own clock. */
	REQUIRE(gettimeofday(&now, NULL) == 0 && labs(time(NULL) - now.tv_sec) <= 1);
	printf("libc %d: TIME %ld\n", identifier, (long) now.tv_sec);
	REQUIRE(clock_getres(CLOCK_REALTIME, &resolution) == 0 && resolution.tv_nsec == 10000000);
	REQUIRE(sigemptyset(&action.sa_mask) == 0 && sigaction(SIGALRM, &action, NULL) == 0);
	REQUIRE(clock_gettime(CLOCK_MONOTONIC, &start) == 0);
	REQUIRE(alarm(5) == 0 && alarm(1) == 5);
	caught64 = 0;
	/* The other window may have run between the two calls. */
	status = (int) sleep(3);
	REQUIRE((status == 1 || status == 2) && caught64 == SIGALRM && elapsed64(&start) >= 1000);
	REQUIRE(alarm(0) == 0);
	REQUIRE(clock_gettime(CLOCK_MONOTONIC, &start) == 0);
	REQUIRE(setitimer(ITIMER_REAL, &often, NULL) == 0);
	for (int i = 0; i < 4; i++) { REQUIRE(pause() == -1 && errno == EINTR); }
	REQUIRE(elapsed64(&start) >= 110 && getitimer(ITIMER_REAL, &left) == 0);
	REQUIRE(left.it_interval.tv_usec == 20000 && left.it_value.tv_usec > 0);
	child = fork();
	if (child == 0) { _exit(getitimer(ITIMER_REAL, &left) != 0 || left.it_value.tv_usec != 0); }
	REQUIRE(setitimer(ITIMER_REAL, &off, NULL) == 0);
	REQUIRE(waitpid(child, &status, 0) == child && status == 0);
	REQUIRE(setitimer(ITIMER_VIRTUAL, &off, NULL) == -1 && errno == EINVAL);
	child = fork();
	if (child == 0) {
		REQUIRE(signal(SIGALRM, SIG_DFL) != SIG_ERR);
		(void) alarm(1);
		for (;;) { (void) pause(); }
	}
	REQUIRE(waitpid(child, &status, 0) == child && WTERMSIG(status) == SIGALRM);
}

#define SHARED_RW64(fd, offset) \
	mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_SHARED, fd, offset)

/* Shared memory between processes, without a name and then without a
 * descriptor; and a file through its mappings and calls at once.
 */
static void maps64(void)
{
	char name[32], byte = 0;
	int fd, status;

	REQUIRE(snprintf(name, sizeof(name), "/probe-%d", getpid()) > 0);
	fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
	REQUIRE(fd >= 0 && fcntl(fd, F_GETFD) == FD_CLOEXEC);
	REQUIRE(shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600) == -1 && errno == EEXIST);
	REQUIRE(SHARED_RW64(fd, 0) == MAP_FAILED && errno == ENXIO);
	REQUIRE(ftruncate(fd, 8192) == 0);
	char *shared = SHARED_RW64(fd, 4096);
	REQUIRE(shared != MAP_FAILED && shared[0] == 0);
	REQUIRE(shm_unlink(name) == 0 && shm_unlink(name) == -1 && errno == ENOENT);
	REQUIRE(shm_open(name, O_RDWR, 0) == -1 && errno == ENOENT);
	pid_t child = fork();
	REQUIRE(child >= 0);
	if (child == 0) {
		while (((volatile char *) shared)[0] != 'p') { usleep(1000); }
		shared[1] = 'c';
		_exit(pread(fd, &byte, 1, 4096) == 1 && byte == 'p' ? 9 : 1);
	}
	shared[0] = 'p';
	REQUIRE(waitpid(child, &status, 0) == child && WEXITSTATUS(status) == 9);
	REQUIRE(shared[1] == 'c' && pwrite(fd, "w", 1, 4098) == 1 && shared[2] == 'w');
	REQUIRE(close(fd) == 0 && shared[0] == 'p' && munmap(shared, 4096) == 0);

	/* The same on tmpfs and, in the working directory, on the boot volume. */
	for (int i = 0; i < 2; i++) {
		REQUIRE(snprintf(name, sizeof(name), "%sMAP%d.TXT", i ? "" : "/tmp/", getpid()) > 0);
		fd = open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
		REQUIRE(fd >= 0 && write(fd, "hello world", 11) == 11);
		shared = SHARED_RW64(fd, 0);
		char *copy = mmap(NULL, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
		REQUIRE(shared != MAP_FAILED && copy != MAP_FAILED && shared[11] == 0);
		shared[0] = 'J'; copy[1] = 'x';
		REQUIRE(pread(fd, &byte, 1, 0) == 1 && byte == 'J');
		REQUIRE(pread(fd, &byte, 1, 1) == 1 && byte == 'e' && copy[0] == 'h');
		REQUIRE(lseek(fd, 6, SEEK_SET) == 6 && write(fd, "W", 1) == 1 && shared[6] == 'W');
		REQUIRE(msync(shared, 4096, MS_SYNC) == 0 && msync(shared, 4096, 0) == -1);
		REQUIRE(errno == EINVAL && msync(shared, 1 << 20, MS_ASYNC) == -1 && errno == ENOMEM);
		int other = open(name, O_WRONLY | O_TRUNC);
		REQUIRE(other >= 0 && shared[0] == 0 && close(other) == 0);
		REQUIRE(ftruncate(fd, 5) == 0);
		shared[4] = '!'; shared[5] = '?';
		REQUIRE(close(fd) == 0 && munmap(shared, 4096) == 0 && munmap(copy, 4096) == 0);
		fd = open(name, O_RDONLY);
		char text[8] = {0};
		REQUIRE(fd >= 0 && read(fd, text, 8) == 5 && memcmp(text, "\0\0\0\0!", 5) == 0);
		REQUIRE(SHARED_RW64(fd, 0) == MAP_FAILED && errno == EACCES);
		copy = mmap(NULL, 4096, PROT_READ, MAP_SHARED, fd, 0);
		REQUIRE(copy != MAP_FAILED && copy[4] == '!');
		REQUIRE(mprotect(copy, 4096, PROT_READ | PROT_WRITE) == -1 && errno == EACCES);
		REQUIRE(munmap(copy, 4096) == 0 && close(fd) == 0);
	}
}

static int ended64(pid_t child)
{
	int status;

	REQUIRE(waitpid(child, &status, 0) == child);
	return WIFEXITED(status) ? WEXITSTATUS(status) : -WTERMSIG(status);
}

/* A process of `user`, which sleeps until a signal ends it. */
static pid_t sleeper64(uid_t user)
{
	int ready[2];
	char byte;

	REQUIRE(pipe(ready) == 0);
	pid_t child = fork();
	REQUIRE(child >= 0);
	if (child == 0) {
		REQUIRE(setsid() == getpid() && setuid(user) == 0 && write(ready[1], "r", 1) == 1);
		for (;;) { pause(); }
	}
	REQUIRE(read(ready[0], &byte, 1) == 1 && close(ready[0]) == 0 && close(ready[1]) == 0);
	return child;
}

/* Root, user A and user B: changing IDs and signalling each other. */
static void users64(void)
{
	enum { A64 = 1000, B64 = 1001 };
	const gid_t groups[2] = {7, 8};
	gid_t seen[NGROUPS_MAX];

	REQUIRE(getuid() == 0 && geteuid() == 0 && getgid() == 0 && getegid() == 0);
	REQUIRE(getgroups(0, NULL) == 0);
	pid_t mine = sleeper64(A64), other = sleeper64(B64), root = sleeper64(0);
	pid_t child = fork();
	REQUIRE(child >= 0);
	if (child == 0) {
		/* A reaches only A. */
		REQUIRE(setgroups(2, groups) == 0 && setgid(100) == 0 && setuid(A64) == 0);
		REQUIRE(getuid() == A64 && geteuid() == A64 && getegid() == 100);
		REQUIRE(getgroups(NGROUPS_MAX, seen) == 2 && seen[0] == 7 && seen[1] == 8);
		REQUIRE(getgroups(1, seen) == -1 && errno == EINVAL);
		REQUIRE(setuid(0) == -1 && errno == EPERM && setuid(B64) == -1 && errno == EPERM);
		REQUIRE(setgid(0) == -1 && errno == EPERM && setgroups(0, NULL) == -1 && errno == EPERM);
		REQUIRE(setreuid(0, -1) == -1 && setresgid(-1, -1, 0) == -1 && geteuid() == A64);
		REQUIRE(kill(root, SIGTERM) == -1 && errno == EPERM);
		REQUIRE(kill(other, 0) == -1 && errno == EPERM);
		REQUIRE(kill(-other, SIGKILL) == -1 && errno == EPERM);
		REQUIRE(kill(other, SIGCONT) == -1 && errno == EPERM);
		REQUIRE(kill(mine, 0) == 0 && kill(mine, SIGTERM) == 0);
		_exit(9);
	}
	REQUIRE(ended64(child) == 9 && ended64(mine) == -SIGTERM);
	REQUIRE(kill(other, 0) == 0 && kill(root, 0) == 0);
	child = fork();
	REQUIRE(child >= 0);
	if (child == 0) {
		char *args[] = {"libcprobe", "user", NULL};
		char *env[] = {NULL};

		/* A saved ID allows the way back, exec forgets it. */
		REQUIRE(setgroups(2, groups) == 0 && setgid(100) == 0);
		REQUIRE(seteuid(B64) == 0 && getuid() == 0 && kill(other, 0) == 0);
		REQUIRE(kill(root, 0) == 0);
		REQUIRE(seteuid(0) == 0 && setreuid(A64, B64) == 0);
		REQUIRE(seteuid(A64) == 0 && kill(other, 0) == -1 && seteuid(B64) == 0);
		REQUIRE(seteuid(0) == -1 && kill(root, 0) == -1 && kill(other, 0) == 0);
		execve("/bin/libcprobe", args, env);
		REQUIRE(0);
	}
	REQUIRE(ended64(child) == 43);
	REQUIRE(kill(other, SIGKILL) == 0 && kill(root, SIGKILL) == 0);
	REQUIRE(ended64(other) == -SIGKILL && ended64(root) == -SIGKILL);
}

/* The user and group files that the runner made, bad lines and all. */
static void accounts64(void)
{
	static char room[8192];
	const gid_t before = 77;
	struct passwd user, *found;
	struct group group, *team;
	gid_t list[NGROUPS_MAX];
	int count = NGROUPS_MAX, entries = 0;

	found = getpwuid(0);
	REQUIRE(found != NULL && strcmp(found->pw_name, "root") == 0 && found->pw_gid == 0);
	REQUIRE(strcmp(found->pw_shell, "/bin/sh") == 0);
	/* No bad line counts, least of all as root. */
	setpwent();
	while ((found = getpwent()) != NULL) { entries++; }
	endpwent();
	REQUIRE(entries == 5);
	errno = 0;
	REQUIRE(getpwnam("blank") == NULL && getpwnam("wrapped") == NULL && errno == 0);
	REQUIRE(getpwnam("tail") == NULL && getpwuid(5) == NULL && getpwuid(-1) == NULL);
	found = getpwuid(4294967294U);
	REQUIRE(found != NULL && strcmp(found->pw_name, "highest") == 0 && found->pw_shell[0] == 0);
	/* The last line lacks its newline. */
	found = getpwnam("last");
	REQUIRE(found != NULL && found->pw_uid == 1004 && strcmp(found->pw_shell, "/bin/zsh") == 0);
	REQUIRE(getpwnam_r("last", &user, room, sizeof(room), &found) == 0 && found == &user);
	REQUIRE(strcmp(user.pw_gecos, "The Last") == 0 && strcmp(user.pw_dir, "/home/last") == 0);
	REQUIRE(user.pw_gecos >= room && user.pw_gecos < room + sizeof(room));
	/* "last", "x", "The Last", "/home/last" and "/bin/zsh" exactly. */
	memset(room, '#', sizeof(room));
	REQUIRE(getpwuid_r(1004, &user, room, 35, &found) == ERANGE && found == NULL);
	REQUIRE(room[0] == '#' && getpwuid_r(1004, &user, room, 36, &found) == 0 && found == &user);
	REQUIRE(room[36] == '#' && strcmp(user.pw_name, "last") == 0);
	REQUIRE(getpwnam_r("nobody", &user, room, sizeof(room), &found) == 0 && found == NULL);
	REQUIRE(getpwnam_r("long", &user, room, sizeof(room), &found) == 0 && found == &user);
	REQUIRE(strlen(user.pw_gecos) == 3000);

	team = getgrnam("team");
	REQUIRE(team != NULL && team->gr_gid == 2000 && strcmp(team->gr_mem[0], "last") == 0);
	REQUIRE(strcmp(team->gr_mem[1], "other") == 0 && team->gr_mem[2] == NULL);
	/* At every alignment: three pointers, "last", "other", "team" and "x". */
	for (size_t i = 0; i < 8; i++) {
		size_t need = -(uintptr_t) (room + i) % 8 + 42;

		REQUIRE(getgrnam_r("team", &group, room + i, need - 1, &team) == ERANGE && team == NULL);
		REQUIRE(getgrgid_r(2000, &group, room + i, need, &team) == 0 && team == &group);
		REQUIRE((uintptr_t) group.gr_mem % 8 == 0 && strcmp(group.gr_mem[1], "other") == 0);
		REQUIRE(strcmp(group.gr_name, "team") == 0 && strcmp(group.gr_passwd, "x") == 0);
	}
	REQUIRE(getgrgid_r(9, &group, room, sizeof(room), &team) == 0 && team == NULL);
	errno = 0;
	REQUIRE(getgrnam("bare") == NULL && errno == 0 && getgrgid(0)->gr_mem[0] == NULL);

	REQUIRE(getgrouplist("last", 3000, list, &count) == 2 && count == 2);
	REQUIRE(list[0] == 3000 && list[1] == 2000);
	pid_t child = fork();
	REQUIRE(child >= 0);
	if (child == 0) {
		REQUIRE(initgroups("last", 1004) == 0 && getgroups(NGROUPS_MAX, list) == 3);
		REQUIRE(list[0] == 1004 && list[1] == 2000 && list[2] == 3000);
		/* Too many groups change none. */
		REQUIRE(setgroups(1, &before) == 0 && initgroups("many", 1) == -1 && errno == E2BIG);
		REQUIRE(getgroups(NGROUPS_MAX, list) == 1 && list[0] == before);
		REQUIRE(setuid(1004) == 0 && initgroups("last", 1004) == -1 && errno == EPERM);
		_exit(24);
	}
	REQUIRE(ended64(child) == 24);
}

static int mode_is64(const char *path, mode_t mode, uid_t uid, gid_t gid)
{
	struct stat info;

	return stat(path, &info) == 0 && (info.st_mode & 07777) == mode && info.st_uid == uid &&
		info.st_gid == gid;
}

/* open() fails with `error`, or works if that is 0. */
static int opens64(const char *path, int flags, int error)
{
	int fd = open(path, flags, 0666);

	return fd >= 0 ? close(fd) == 0 && error == 0 : errno == error;
}

static void become64(uid_t user, gid_t group)
{
	const gid_t shared = 50;

	REQUIRE(setgroups(1, &shared) == 0 && setgid(group) == 0 && setuid(user) == 0);
}

/* Root, A and B (both in group 50) on files of ext2 and /tmp. */
static void files64(void)
{
	enum { A64 = 1000, B64 = 1001 };
	struct stat info;
	struct timespec now;
	pid_t child;
	int fd, ends[2];

	REQUIRE(umask(027) == 022 && mkdir("/perm", 01777) == 0 && mode_is64("/perm", 01750, 0, 0));
	REQUIRE(chmod("/perm", 01777) == 0 && mkdir("/perm/shut", 0700) == 0);
	REQUIRE(close(open("/perm/root", O_WRONLY | O_CREAT, 0666)) == 0);
	REQUIRE(mode_is64("/perm/root", 0640, 0, 0));
	REQUIRE(access("/perm/root", R_OK | W_OK) == 0 && access("/perm/root", X_OK) == -1);
	REQUIRE(errno == EACCES && access("/perm/none", F_OK) == -1 && errno == ENOENT);
	child = fork();
	REQUIRE(child >= 0);
	if (child == 0) {
		char *args[] = {"libcprobe", "user", NULL};
		char *env[] = {NULL};

		/* A: what is root's, then A's own. */
		REQUIRE(umask(077) == 027);
		become64(A64, 100);
		REQUIRE(opens64("/perm/root", O_RDONLY, EACCES) && opens64("/perm/root", O_WRONLY, EACCES));
		REQUIRE(opens64("/perm/shut/x", O_RDONLY, EACCES) && chdir("/perm/shut") == -1);
		REQUIRE(opens64("/new", O_WRONLY | O_CREAT, EACCES) && opens64("/boot/new", O_WRONLY |
			O_CREAT, EACCES) && opens64("/hello.txt", O_RDONLY, 0));
		REQUIRE(mkdir("/new", 0777) == -1 && errno == EACCES && truncate("/hello.txt", 0) == -1);
		REQUIRE(unlink("/perm/root") == -1 && errno == EPERM && unlink("/hello.txt") == -1);
		REQUIRE(errno == EACCES && rename("/hello.txt", "/perm/h") == -1 && errno == EACCES);
		REQUIRE(chmod("/perm/root", 0777) == -1 && errno == EPERM);
		REQUIRE(chown("/perm/root", A64, -1) == -1 && errno == EPERM);
		fd = open("/perm/a", O_RDWR | O_CREAT | O_EXCL, 0666);
		REQUIRE(fd >= 0 && mode_is64("/perm/a", 0600, A64, 100));
		REQUIRE(fchown(fd, -1, 50) == 0 && fchmod(fd, 0640) == 0 && fstat(fd, &info) == 0);
		REQUIRE(info.st_uid == A64 && info.st_gid == 50 && (info.st_mode & 07777) == 0640);
		REQUIRE(clock_gettime(CLOCK_REALTIME, &now) == 0 && info.st_mtim.tv_sec <= now.tv_sec);
		REQUIRE(now.tv_sec - info.st_mtim.tv_sec < 60 && now.tv_sec > 1000000000);
		REQUIRE(fchown(fd, B64, -1) == -1 && errno == EPERM && fchown(fd, -1, 0) == -1);
		REQUIRE(write(fd, "a's\n", 4) == 4 && close(fd) == 0);
		REQUIRE(fchmodat(AT_FDCWD, "/perm/a", 0640, 0) == 0 && lchown("/perm/a", -1, 50) == 0);
		REQUIRE(close(open("/tmp/a", O_WRONLY | O_CREAT, 0600)) == 0);
		REQUIRE(mode_is64("/tmp/a", 0600, A64, 100) && mode_is64("/tmp", 01777, 0, 0));
		/* Running takes execute permission, not reading; FAT is for all. */
		REQUIRE(execve("/perm/a", args, env) == -1 && errno == EACCES);
		REQUIRE(execve("/perm", args, env) == -1 && errno == EACCES);
		REQUIRE(access("/bin/libcprobe", R_OK | X_OK) == 0 && access("/bin/sh", W_OK) == -1);
		_exit(21);
	}
	REQUIRE(ended64(child) == 21 && umask(022) == 027);
	child = fork();
	REQUIRE(child >= 0);
	if (child == 0) {
		/* B: A's file through the group, and never its name. */
		become64(B64, 101);
		REQUIRE(opens64("/perm/a", O_RDONLY, 0) && opens64("/perm/a", O_RDWR, EACCES));
		REQUIRE(chmod("/perm/a", 0666) == -1 && errno == EPERM && unlink("/perm/a") == -1);
		REQUIRE(errno == EPERM && rename("/perm/a", "/perm/b") == -1 && errno == EPERM);
		REQUIRE(opens64("/tmp/a", O_RDONLY, EACCES) && unlink("/tmp/a") == -1 && errno == EPERM);
		REQUIRE(close(open("/perm/b", O_WRONLY | O_CREAT, 0666)) == 0);
		REQUIRE(mode_is64("/perm/b", 0644, B64, 101) && unlink("/perm/b") == 0);
		_exit(22);
	}
	REQUIRE(ended64(child) == 22);
	child = fork();
	REQUIRE(child >= 0);
	if (child == 0) {
		/* access() asks for the real user, open() for the effective one. */
		REQUIRE(setegid(100) == 0 && seteuid(A64) == 0);
		REQUIRE(access("/perm/root", R_OK) == 0 && opens64("/perm/root", O_RDONLY, EACCES));
		REQUIRE(faccessat(AT_FDCWD, "/perm/root", R_OK, AT_EACCESS) == -1 && errno == EACCES);
		REQUIRE(opens64("/tmp/a", O_RDONLY, 0) && unlink("/tmp/a") == 0);
		_exit(23);
	}
	REQUIRE(ended64(child) == 23);
	child = fork();
	REQUIRE(child >= 0);
	if (child == 0) {
		char *args[] = {"probe", NULL};
		char *env[] = {NULL};

		/* A set-ID program is refused to whom it would change. */
		REQUIRE(chown("/perm/a", B64, 0) == 0 && chmod("/perm/a", 04755) == 0);
		REQUIRE(execve("/perm/a", args, env) == -1 && errno == ENOTSUP);
		REQUIRE(seteuid(B64) == 0 && execve("/perm/a", args, env) == -1 && errno == ENOEXEC);
		_exit(24);
	}
	REQUIRE(ended64(child) == 24);
	/* Root takes anything away; what has no modes says so. */
	REQUIRE(unlink("/perm/a") == 0 && unlink("/perm/root") == 0 && rmdir("/perm/shut") == 0);
	REQUIRE(rmdir("/perm") == 0 && mode_is64("/boot", 0755, 0, 0));
	REQUIRE(chmod("/boot/libcprobe", 0700) == -1 && errno == ENOTSUP && pipe(ends) == 0);
	REQUIRE(fchmod(ends[0], 0600) == -1 && errno == ENOTSUP);
	REQUIRE(close(ends[0]) == 0 && close(ends[1]) == 0);
}

static void waits64(void)
{
	const struct timespec nap = {0, 200000000};
	struct timespec start, left;
	struct timeval limit = {0, 50000};
	struct sigaction action = {.sa_handler = catch64};
	struct pollfd files[2];
	fd_set reads, writes;
	sigset_t set, none;
	int ends[2], status;
	pid_t child;

	REQUIRE(pipe(ends) == 0 && clock_gettime(CLOCK_MONOTONIC, &start) == 0);
	files[0] = (struct pollfd) {.fd = ends[0], .events = POLLIN};
	files[1] = (struct pollfd) {.fd = 31, .events = POLLIN};
	REQUIRE(poll(files, 1, 100) == 0 && elapsed64(&start) >= 100);
	REQUIRE(poll(files, 2, -1) == 1 && files[1].revents == POLLNVAL);
	child = fork();
	if (child == 0) {
		_exit(nanosleep(&nap, NULL) != 0 || write(ends[1], "x", 1) != 1);
	}
	REQUIRE(poll(files, 1, -1) == 1 && files[0].revents == POLLIN);
	REQUIRE(waitpid(child, &status, 0) == child && status == 0);
	FD_ZERO(&reads); FD_ZERO(&writes);
	FD_SET(ends[0], &reads); FD_SET(ends[1], &reads); FD_SET(ends[1], &writes);
	REQUIRE(select(ends[1] + 1, &reads, &writes, NULL, NULL) == 2);
	REQUIRE(FD_ISSET(ends[0], &reads) && !FD_ISSET(ends[1], &reads));
	REQUIRE(FD_ISSET(ends[1], &writes) && read(ends[0], &status, 1) == 1);
	REQUIRE(select(ends[0] + 1, &reads, NULL, NULL, &limit) == 0 && !FD_ISSET(ends[0], &reads));
	FD_SET(31, &reads);
	REQUIRE(select(32, &reads, NULL, NULL, NULL) == -1 && errno == EBADF);

	/* A signal let in only by pselect ends it, before it could be missed. */
	sigemptyset(&action.sa_mask); sigemptyset(&none);
	sigemptyset(&set); sigaddset(&set, SIGUSR1);
	REQUIRE(sigaction(SIGUSR1, &action, NULL) == 0);
	REQUIRE(sigprocmask(SIG_BLOCK, &set, NULL) == 0 && raise(SIGUSR1) == 0);
	caught64 = 0;
	REQUIRE(pselect(0, NULL, NULL, NULL, NULL, &none) == -1 && errno == EINTR);
	REQUIRE(caught64 == SIGUSR1 && sigprocmask(SIG_BLOCK, NULL, &none) == 0);
	REQUIRE(sigismember(&none, SIGUSR1) && sigprocmask(SIG_UNBLOCK, &set, NULL) == 0);
	child = fork();
	if (child == 0) {
		(void) nanosleep(&nap, NULL);
		_exit(kill(getppid(), SIGUSR1) != 0);
	}
	REQUIRE(nanosleep(&(struct timespec) {5, 0}, &left) == -1 && errno == EINTR);
	REQUIRE(left.tv_sec == 4 && waitpid(child, &status, 0) == child && status == 0);

	/* A stop makes a sleep neither shorter nor start over. */
	REQUIRE(clock_gettime(CLOCK_MONOTONIC, &start) == 0);
	child = fork();
	if (child == 0) { _exit((int) sleep(1)); }
	REQUIRE(nanosleep(&nap, NULL) == 0 && kill(child, SIGSTOP) == 0);
	REQUIRE(waitpid(child, &status, WUNTRACED) == child && WIFSTOPPED(status));
	REQUIRE(nanosleep(&nap, NULL) == 0 && kill(child, SIGCONT) == 0);
	REQUIRE(waitpid(child, &status, 0) == child && status == 0);
	REQUIRE(elapsed64(&start) >= 1000 && elapsed64(&start) < 1390);
	REQUIRE(close(ends[0]) == 0 && close(ends[1]) == 0);
	printf("libc %d: POLL PASS\n", identifier);
}

static void fork_probe64(void)
{
	int status = 0;
	pid_t parent = getpid();
	unsigned int saved_tls = initialized;
	char byte;
	int fd = open("libc.txt", O_RDONLY);

	REQUIRE(fd == 3);
	REQUIRE(unix64_syscall6(UNIX64_SYS_SIGNAL_RETURN, 0, 0, 0, 0, 0, 0) == -EINVAL);
	REQUIRE(unix64_syscall6(UNIX64_SYS_SIGNAL_SET, (uintptr_t) &private_data64,
		(uintptr_t) signal_restorer64, 0, 0, 0, 0) == -EFAULT);
	REQUIRE(unix64_syscall6(UNIX64_SYS_SIGNAL_SET, (uintptr_t) signal_handler64,
		(uintptr_t) signal_restorer64, 0, 0, 0, 0) == 0);
	fp_control64(1, 0);
	for (int round = 0; round < 8; round++) {
		REQUIRE(lseek(fd, 0, SEEK_SET) == 0);
		errno = EDOM;
		pid_t child = fork();

		REQUIRE(child >= 0);
		fp_control64(1, 1);
		if (child == 0) {
			REQUIRE(getppid() == parent && getpid() != parent);
			REQUIRE(initialized == saved_tls && private_data64 == 71 && errno == EDOM);
			initialized = 0xabcdef; private_data64 = 99;
			REQUIRE(read(fd, &byte, 1) == 1 && byte == 'l');
			REQUIRE(unix64_syscall6(UNIX64_SYS_SIGNAL_RAISE, 0, 0, 0, 0, 0, 0) == 0);
			REQUIRE(signal_count64 == 1);
			fp_control64(1, 1);
			if (round % 2) {
				char *args[] = {"libcprobe", "child", NULL};
				char *env[] = {NULL};

				REQUIRE(open("libc.txt", O_RDONLY | O_CLOEXEC) == 4);
				REQUIRE(execve("absent", args, env) == -1 && errno == ENOENT);
				REQUIRE(initialized == 0xabcdef && private_data64 == 99);
				execve("libcprobe", args, env); REQUIRE(0);
			}
			_exit(43);
		}
		REQUIRE(unix64_syscall6(UNIX64_SYS_WAITPID, child, 1, 0, 0, 0, 0) == -EFAULT);
		REQUIRE(waitpid(child, &status, 0) == child);
		REQUIRE(WIFEXITED(status) && WEXITSTATUS(status) == 43);
		REQUIRE(waitpid(child, &status, WNOHANG) == -1 && errno == ECHILD);
		REQUIRE(initialized == saved_tls && private_data64 == 71 && signal_count64 == 0);
		REQUIRE(lseek(fd, 0, SEEK_CUR) == 1);
		REQUIRE(read(fd, &byte, 1) == 1 && byte == 'i');
	}
	REQUIRE(close(fd) == 0);
	pid_t signaller = fork();

	REQUIRE(signaller >= 0);
	if (signaller == 0) {
		struct UNIX_TIMESPEC64 delay = {0, 100000000};
		int32_t word = 0;

		REQUIRE(unix64_syscall6(UNIX64_SYS_FUTEX_WAIT, (uintptr_t) &word, 0,
			(uintptr_t) &delay, 0, 0, 0) == -ETIMEDOUT);
		REQUIRE(unix64_syscall6(UNIX64_SYS_SIGNAL_SEND, parent, 0, 0, 0, 0, 0) == 0);
		REQUIRE(unix64_syscall6(UNIX64_SYS_FUTEX_WAIT, (uintptr_t) &word, 0,
			(uintptr_t) &delay, 0, 0, 0) == -ETIMEDOUT);
		_exit(44);
	}
	REQUIRE(waitpid(signaller, &status, 0) == -1 && errno == EINTR);
	REQUIRE(signal_count64 == 1);
	fp_control64(1, 1);
	REQUIRE(waitpid(signaller, &status, 0) == signaller && WEXITSTATUS(status) == 44);
	pid_t interruptor = fork();

	REQUIRE(interruptor >= 0);
	if (interruptor == 0) {
		struct UNIX_TIMESPEC64 delay = {0, 100000000};
		int32_t word = 0;

		REQUIRE(unix64_syscall6(UNIX64_SYS_FUTEX_WAIT, (uintptr_t) &word, 0,
			(uintptr_t) &delay, 0, 0, 0) == -ETIMEDOUT);
		REQUIRE(unix64_syscall6(UNIX64_SYS_SIGNAL_SEND, parent, 0, 0, 0, 0, 0) == 0);
		_exit(45);
	}
	/* No syscall in this bounded loop: delivery must cross a timer IRQ. */
	for (uint64_t spin = 0; signal_count64 == 1 && spin < 2000000000ULL; spin++) {
		__asm__ volatile ("" ::: "memory");
	}
	REQUIRE(signal_count64 == 2);
	fp_control64(1, 1);
	REQUIRE(waitpid(interruptor, &status, 0) == interruptor && WEXITSTATUS(status) == 45);
	pid_t faulty = fork();

	REQUIRE(faulty >= 0);
	if (faulty == 0) { __builtin_trap(); }
	REQUIRE(waitpid(faulty, &status, 0) == faulty);
	REQUIRE(WIFSIGNALED(status) && WTERMSIG(status) == 4);
	REQUIRE(unix64_syscall6(UNIX64_SYS_SIGNAL_RAISE, 0, 0, 0, 0, 0, 0) == 0);
	REQUIRE(signal_count64 == 3 && initialized == saved_tls);
	fp_control64(1, 1); fp_control64(0, 0);
	printf("libc %d: FORK PASS\n", identifier);
}

static void directories64(const char *path)
{
	struct dirent *entry, **list;
	struct stat info;
	char child[320];
	DIR *dir;
	int fd;
	long position;

	REQUIRE(opendir("/hello.txt") == NULL && errno == ENOTDIR);
	REQUIRE(opendir("/missing") == NULL && errno == ENOENT);
	fd = open("/hello.txt", O_RDONLY);
	REQUIRE(fd >= 0 && fdopendir(fd) == NULL && errno == ENOTDIR && close(fd) == 0);
	REQUIRE(snprintf(child, sizeof(child), "%s/", path) > 0);
	size_t prefix = strlen(child);

	/* Enough maximum-length names for a second directory block. */
	for (int i = 0; i < 18; i++) {
		memcpy(child + prefix, "한글", 6);
		memset(child + prefix + 6, 'a' + i, 249);
		child[prefix + 255] = 0;
		REQUIRE(close(open(child, O_WRONLY | O_CREAT | O_EXCL, 0600)) == 0);
	}
	dir = opendir(path);
	REQUIRE(dir && fcntl(dirfd(dir), F_GETFD) == FD_CLOEXEC);
	REQUIRE(fstat(dirfd(dir), &info) == 0 && S_ISDIR(info.st_mode));
	entry = readdir(dir);
	REQUIRE(entry && !strcmp(entry->d_name, ".") && entry->d_ino == info.st_ino);
	position = telldir(dir);
	REQUIRE(position == entry->d_off && position > 0);
	entry = readdir(dir);
	REQUIRE(entry && !strcmp(entry->d_name, "..") && entry->d_type == DT_DIR);
	unsigned int seen = 0;

	while ((entry = readdir(dir)) != NULL) {
		REQUIRE(entry->d_type == DT_REG && strlen(entry->d_name) == 255);
		REQUIRE(!memcmp(entry->d_name, "한글", 6));
		unsigned int index = (unsigned int) (entry->d_name[6] - 'a');

		REQUIRE(index < 18 && !(seen & (1U << index)));
		seen |= 1U << index;
		memcpy(child + prefix, entry->d_name, 256);
		REQUIRE(stat(child, &info) == 0 && entry->d_ino == info.st_ino);
	}
	REQUIRE(seen == (1U << 18) - 1);
	errno = EDOM;
	REQUIRE(readdir(dir) == NULL && errno == EDOM);
	seekdir(dir, position);
	entry = readdir(dir);
	REQUIRE(entry && !strcmp(entry->d_name, ".."));
	rewinddir(dir);
	entry = readdir(dir);
	REQUIRE(entry && !strcmp(entry->d_name, ".") && closedir(dir) == 0);
	fd = open(path, O_RDONLY | O_DIRECTORY);
	REQUIRE(fd >= 0 && (dir = fdopendir(fd)) && dirfd(dir) == fd);
	REQUIRE(fcntl(fd, F_GETFD) == FD_CLOEXEC && fchdir(fd) == -1 && errno == ENOTSUP);
	REQUIRE(close(fd) == 0 && readdir(dir) == NULL && errno == EBADF);
	REQUIRE(closedir(dir) == -1 && errno == EBADF);
	for (int i = 0; i < 36; i++) {
		REQUIRE(scandir("/dev", &list, NULL, NULL) == 7);
		for (int j = 0; j < 7; j++) { free(list[j]); }
		free(list);
	}
}

int main(int argc, char **argv)
{
	char buffer[32];
	char *allocation;
	int fd, round;
	struct timespec before, after;
	struct UNIX_TIMESPEC64 timeout = {0, 10000000};
	int32_t futex = 7;
	pid_t pid = getpid();

	if (argc == 2 && strcmp(argv[1], "user") == 0) {
		uid_t ids[3];

		REQUIRE(getresuid(&ids[0], &ids[1], &ids[2]) == 0);
		REQUIRE(ids[0] == 1000 && ids[1] == 1001 && ids[2] == 1001);
		REQUIRE(getauxval(AT_UID) == 1000 && getauxval(AT_EUID) == 1001);
		REQUIRE(getauxval(AT_GID) == 100 && getauxval(AT_EGID) == 100);
		REQUIRE(seteuid(0) == -1 && errno == EPERM && getgroups(0, NULL) == 2);
		_exit(43);
	}
	if (argc == 2 && strcmp(argv[1], "child") == 0) {
		REQUIRE(constructor_ran && initialized == 0x12345678 && zeroed == 0);
		REQUIRE(read(3, buffer, 1) == 1 && buffer[0] == 'i');
		REQUIRE(lseek(3, 1, SEEK_SET) == 1);
		REQUIRE(read(4, buffer, 1) == -1 && errno == EBADF);
		/* Libc's own handler, which has nothing to cancel. */
		REQUIRE(unix64_syscall6(UNIX64_SYS_SIGNAL_RAISE, 0, 0, 0, 0, 0, 0) == 0);
		_exit(43);
	}
	REQUIRE(argc == 3 && constructor_ran);
	identifier = atoi(argv[1]); round = atoi(argv[2]);
	REQUIRE(identifier == 1 || identifier == 2);
	/* exec keeps the caller's directory; the launcher never set one. The FAT
	 * payload below is named relative to /boot.
	 */
	REQUIRE(getcwd(buffer, sizeof(buffer)) == buffer);
	REQUIRE(strcmp(buffer, round == 0 ? "/dir" : round == 1 ? "/boot" : "/") == 0);
	REQUIRE(chdir("/boot") == 0);
	if (round < 2) {
		REQUIRE(read(3, buffer, sizeof(buffer)) == 6 && memcmp(buffer, "input\n", 6) == 0);
		REQUIRE(read(4, buffer, sizeof(buffer)) == -1 && errno == EBADF);
		REQUIRE(close(3) == 0);
	}
	REQUIRE(pid > 1 && getppid() == 1);
	REQUIRE(getenv("MOWKOW_LIBC") != NULL);
	REQUIRE(strcmp(getenv("MOWKOW_LIBC"), "static") == 0);
	REQUIRE(getauxval(AT_PAGESZ) == 4096 && getauxval(AT_PHENT) == 56);
	REQUIRE(getauxval(AT_PHNUM) > 0 && getauxval(AT_PHDR) != 0);
	REQUIRE(getauxval(AT_RANDOM) != 0);
	REQUIRE(initialized == 0x12345678 && zeroed == 0);
	initialized = (unsigned int) identifier; zeroed = (unsigned int) pid;
	allocation = calloc(257, 19);
	REQUIRE(allocation != NULL);
	for (int i = 0; i < 257 * 19; i++) { REQUIRE(allocation[i] == 0); }
	memset(allocation, identifier, 257 * 19);
	allocation = realloc(allocation, 16384);
	REQUIRE(allocation != NULL);
	for (int i = 0; i < 257 * 19; i++) { REQUIRE(allocation[i] == identifier); }
	free(allocation);
	allocation = malloc(2 * 1024 * 1024);
	REQUIRE(allocation != NULL);
	memset(allocation, 0x5a, 2 * 1024 * 1024);
	REQUIRE(allocation[0] == 0x5a && allocation[2 * 1024 * 1024 - 1] == 0x5a);
	free(allocation);
	REQUIRE(clock_gettime(CLOCK_MONOTONIC, &before) == 0);
	REQUIRE(unix64_syscall6(UNIX64_SYS_FUTEX_WAIT, (uintptr_t) &futex,
		6, 0, 0, 0, 0) == -EAGAIN);
	REQUIRE(unix64_syscall6(UNIX64_SYS_FUTEX_WAIT, (uintptr_t) &futex,
		7, (uintptr_t) &timeout, 0, 0, 0) == -ETIMEDOUT);
	REQUIRE(clock_gettime(CLOCK_MONOTONIC, &after) == 0);
	REQUIRE((after.tv_sec - before.tv_sec) * 1000000000L +
		after.tv_nsec - before.tv_nsec >= 10000000);
	REQUIRE(unix64_syscall6(UNIX64_SYS_FUTEX_WAKE, (uintptr_t) &futex, 0, 0, 0, 0, 0) == 0);
	errno = 0;
	REQUIRE(open("absent", O_RDONLY) == -1 && errno == ENOENT);
	REQUIRE(write(-1, "x", 1) == -1 && errno == EBADF);
	fd = open("libc.txt", O_RDONLY | O_CLOEXEC);
	REQUIRE(fd >= 3);
	REQUIRE(read(fd, buffer, sizeof(buffer)) == 11 && memcmp(buffer, "libc-input\n", 11) == 0);
	REQUIRE(read(fd, buffer, sizeof(buffer)) == 0);
	/* FAT duplicates share the offset; descriptor flags stay per FD. */
	REQUIRE(fcntl(fd, F_GETFL) == O_RDONLY);
	REQUIRE(write(fd, "x", 1) == -1 && errno == EBADF);
	REQUIRE(fcntl(fd, F_GETFD) == FD_CLOEXEC);
	int copy = fcntl(fd, F_DUPFD, fd);

	REQUIRE(copy > fd && fcntl(copy, F_GETFD) == 0);
	REQUIRE(lseek(copy, 0, SEEK_CUR) == 11);
	/* Status flags belong to the shared OFD. */
	REQUIRE(fcntl(copy, F_SETFL, O_RDWR | O_APPEND | O_NONBLOCK) == 0);
	REQUIRE(fcntl(fd, F_GETFL) == (O_RDONLY | O_APPEND | O_NONBLOCK));
	REQUIRE(fcntl(fd, F_SETFL, 0) == 0 && fcntl(copy, F_GETFL) == O_RDONLY);
	REQUIRE(fcntl(0, F_SETFL, O_NONBLOCK) == 0 && read(0, buffer, 1) == -1);
	REQUIRE(errno == EAGAIN && fcntl(0, F_SETFL, 0) == 0);
	REQUIRE(fcntl(1, F_GETFL) == O_WRONLY);
	REQUIRE(fcntl(copy, F_SETFD, FD_CLOEXEC) == 0 && fcntl(copy, F_GETFD) == FD_CLOEXEC);
	REQUIRE(dup2(fd, copy) == copy && fcntl(copy, F_GETFD) == 0);
	REQUIRE(close(copy) == 0);
	/* Stdio is an ordinary OFD: dup takes the lowest FD and stdin redirects. */
	int saved = dup(0);

	REQUIRE(saved == copy && isatty(saved));
	REQUIRE(write(saved, "x", 1) == -1 && errno == EBADF);
	REQUIRE(dup2(fd, 0) == 0 && !isatty(0) && errno == ENOTTY);
	REQUIRE(lseek(0, 0, SEEK_SET) == 0 && read(0, buffer, 4) == 4);
	REQUIRE(memcmp(buffer, "libc", 4) == 0 && lseek(fd, 0, SEEK_CUR) == 4);
	REQUIRE(dup2(saved, 0) == 0 && isatty(0) && close(saved) == 0);
	REQUIRE(lseek(fd, 5, SEEK_SET) == 5);
	REQUIRE(read(fd, buffer, sizeof(buffer)) == 6 && memcmp(buffer, "input\n", 6) == 0);
	REQUIRE(close(fd) == 0);
	REQUIRE(read(fd, buffer, 1) == -1 && errno == EBADF);
	int ends[2];
	struct stat info, other;

	REQUIRE(pipe(ends) == 0 && fcntl(ends[0], F_GETFD) == 0);
	REQUIRE(fstat(ends[0], &info) == 0 && S_ISFIFO(info.st_mode));
	REQUIRE(write(ends[1], "pipe", 4) == 4 && read(ends[0], buffer, 9) == 4);
	REQUIRE(fcntl(ends[0], F_SETFL, O_NONBLOCK) == 0);
	REQUIRE(read(ends[0], buffer, 1) == -1 && errno == EAGAIN);
	REQUIRE(lseek(ends[0], 0, SEEK_CUR) == -1 && errno == ESPIPE);
	REQUIRE(close(ends[1]) == 0 && read(ends[0], buffer, 1) == 0 && close(ends[0]) == 0);
	REQUIRE(isatty(0) && isatty(1) && isatty(2));
	FILE *stream = fopen("libc.txt", "r");

	REQUIRE(stream != NULL);
	REQUIRE(fgets(buffer, sizeof(buffer), stream) != NULL);
	REQUIRE(strcmp(buffer, "libc-input\n") == 0);
	REQUIRE(fgetc(stream) == EOF && feof(stream) && !ferror(stream));
	REQUIRE(fclose(stream) == 0);
	/* Checked FAT writes: create/truncate, append across OFDs, then readback. */
	REQUIRE(open("libc.out", O_RDONLY | O_CREAT) == -1 && errno == EINVAL);
	REQUIRE(open("libc.out", O_WRONLY | O_EXCL) == -1 && errno == EINVAL);
	fd = open("libc.out", O_WRONLY | O_CREAT | O_TRUNC, 0644);
	REQUIRE(fd >= 0 && close(fd) == 0);
	REQUIRE(open("libc.out", O_WRONLY | O_CREAT | O_EXCL) == -1 && errno == EEXIST);
	fd = open("libc.out", O_WRONLY | O_CREAT | O_TRUNC, 0644);
	REQUIRE(fd >= 0 && fcntl(fd, F_GETFL) == O_WRONLY);
	REQUIRE(write(fd, "abc", 3) == 3 && read(fd, buffer, 1) == -1 && errno == EBADF);
	REQUIRE(close(fd) == 0);
	fd = open("libc.out", O_RDWR | O_APPEND);
	REQUIRE(fd >= 0 && fcntl(fd, F_GETFL) == (O_RDWR | O_APPEND));
	REQUIRE(lseek(fd, 0, SEEK_SET) == 0 && write(fd, "de", 2) == 2);
	REQUIRE(lseek(fd, 0, SEEK_CUR) == 5 && lseek(fd, 0, SEEK_SET) == 0);
	REQUIRE(read(fd, buffer, sizeof(buffer)) == 5 && memcmp(buffer, "abcde", 5) == 0);
	REQUIRE(close(fd) == 0);
	/* Separate OFDs share the FAT entry: another OFD's O_TRUNC shrinks this
	 * reader's view, and its cursor never follows the freed cluster.
	 */
	int reader = open("libc.out", O_RDONLY);

	REQUIRE(reader >= 0 && read(reader, buffer, 2) == 2);
	fd = open("libc.out", O_WRONLY | O_TRUNC);
	REQUIRE(fd >= 0 && write(fd, "xyz", 3) == 3 && close(fd) == 0);
	REQUIRE(lseek(reader, 0, SEEK_CUR) == 2);
	REQUIRE(read(reader, buffer, sizeof(buffer)) == 1 && buffer[0] == 'z');
	REQUIRE(close(reader) == 0);
	/* ftruncate keeps the offset, zero-fills growth and needs write access. */
	fd = open("libc.out", O_RDWR);
	REQUIRE(fd >= 0 && lseek(fd, 2, SEEK_SET) == 2);
	REQUIRE(ftruncate(fd, -1) == -1 && errno == EINVAL);
	REQUIRE(ftruncate(fd, 600) == 0 && lseek(fd, 0, SEEK_CUR) == 2);
	REQUIRE(lseek(fd, 0, SEEK_END) == 600 && lseek(fd, 590, SEEK_SET) == 590);
	REQUIRE(read(fd, buffer, sizeof(buffer)) == 10);
	REQUIRE(memcmp(buffer, "\0\0\0\0\0\0\0\0\0\0", 10) == 0);
	REQUIRE(lseek(fd, 0, SEEK_SET) == 0 && read(fd, buffer, 4) == 4);
	REQUIRE(memcmp(buffer, "xyz\0", 4) == 0);
	REQUIRE(ftruncate(fd, 1) == 0 && lseek(fd, 0, SEEK_CUR) == 1);
	REQUIRE(close(fd) == 0);
	reader = open("libc.out", O_RDONLY);
	REQUIRE(reader >= 0 && ftruncate(reader, 0) == -1 && errno == EBADF);
	REQUIRE(read(reader, buffer, sizeof(buffer)) == 1 && buffer[0] == 'x');
	REQUIRE(close(reader) == 0);
	REQUIRE(ftruncate(1, 0) == -1 && errno == EINVAL);
	/* pread/pwrite leave the shared offset alone; APPEND rejects pwrite. */
	fd = open("libc.out", O_RDWR);
	REQUIRE(fd >= 0 && pwrite(fd, "pq", 2, 1) == 2 && lseek(fd, 0, SEEK_CUR) == 0);
	REQUIRE(pread(fd, buffer, sizeof(buffer), 1) == 2 && memcmp(buffer, "pq", 2) == 0);
	REQUIRE(pread(fd, buffer, 1, 9) == 0 && pread(fd, buffer, 1, -1) == -1 && errno == EINVAL);
	REQUIRE(pwrite(fd, "z", 1, 9) == -1 && errno == ENOTSUP);
	REQUIRE(read(fd, buffer, 1) == 1 && buffer[0] == 'x' && close(fd) == 0);
	fd = open("libc.out", O_WRONLY | O_APPEND);
	REQUIRE(fd >= 0 && pwrite(fd, "z", 1, 0) == -1 && errno == ENOTSUP);
	REQUIRE(pread(fd, buffer, 1, 0) == -1 && errno == EBADF && close(fd) == 0);
	REQUIRE(pread(0, buffer, 1, 0) == -1 && errno == ESPIPE);
	/* stat/fstat translate FAT metadata; dirfds wait for the VFS. */
	fd = open("libc.out", O_RDONLY);
	REQUIRE(fd >= 0 && fstat(fd, &info) == 0 && stat("libc.out", &other) == 0);
	REQUIRE(S_ISREG(info.st_mode) && (info.st_mode & 0777) == 0755 && info.st_size == 3);
	REQUIRE(info.st_ino == other.st_ino && info.st_dev == other.st_dev && info.st_nlink == 1);
	REQUIRE(info.st_mtim.tv_sec == 1767225600 && info.st_blocks == 1);
	REQUIRE(fstatat(AT_FDCWD, "libc.out", &other, 0) == 0 && other.st_ino == info.st_ino);
	REQUIRE(fstatat(fd, "", &other, AT_EMPTY_PATH) == 0 && other.st_size == 3);
	REQUIRE(fstatat(fd, "libc.out", &other, 0) == -1 && errno == ENOTSUP);
	REQUIRE(stat("/boot", &other) == 0 && S_ISDIR(other.st_mode) && other.st_ino == 1);
	REQUIRE(stat("/", &other) == 0 && S_ISDIR(other.st_mode) && other.st_ino != 1);
	REQUIRE(stat("absent", &other) == -1 && errno == ENOENT && close(fd) == 0);
	REQUIRE(fstat(1, &info) == 0 && S_ISCHR(info.st_mode));
	REQUIRE(fstat(99, &info) == -1 && errno == EBADF);
	/* truncate resizes by path; open OFDs see the new size, offsets stay. */
	reader = open("libc.out", O_RDONLY);
	REQUIRE(reader >= 0 && lseek(reader, 2, SEEK_SET) == 2);
	REQUIRE(truncate("libc.out", 5) == 0 && lseek(reader, 0, SEEK_CUR) == 2);
	REQUIRE(read(reader, buffer, sizeof(buffer)) == 3 && memcmp(buffer, "q\0\0", 3) == 0);
	REQUIRE(truncate("libc.out", 3) == 0 && stat("libc.out", &info) == 0);
	REQUIRE(info.st_size == 3 && close(reader) == 0);
	REQUIRE(truncate("libc.out", -1) == -1 && errno == EINVAL);
	REQUIRE(truncate("absent", 0) == -1 && errno == ENOENT);
	REQUIRE(truncate("", 0) == -1 && errno == ENOENT);
	REQUIRE(truncate("/", 0) == -1 && errno == EISDIR);
	/* chdir/getcwd over the FAT mount. */
	char cwd[8];

	REQUIRE(getcwd(cwd, sizeof(cwd)) == cwd && strcmp(cwd, "/boot") == 0);
	REQUIRE(chdir("libc.out") == -1 && errno == ENOTDIR);
	REQUIRE(chdir("absent") == -1 && errno == ENOENT);
	REQUIRE(chdir("/./") == 0 && getcwd(cwd, 1) == NULL && errno == ERANGE);
	REQUIRE(chdir("boot/") == 0);
	fd = open("./libc.out", O_RDONLY);
	REQUIRE(fd >= 0 && stat("../boot/libc.out", &other) == 0 && close(fd) == 0);
	REQUIRE(fchdir(0) == -1 && errno == ENOTDIR);
	REQUIRE(fchdir(99) == -1 && errno == EBADF);
	/* tmpfs on /tmp: holes, path and fd truncate, cwd across the mount. */
	char temporary[16];

	REQUIRE(snprintf(temporary, sizeof(temporary), "/tmp/p%d-%d", identifier, round) > 0);
	fd = open(temporary, O_RDWR | O_CREAT | O_EXCL, 0600);
	REQUIRE(fd >= 0 && write(fd, "hello", 5) == 5);
	REQUIRE(open(temporary, O_RDWR | O_CREAT | O_EXCL, 0600) == -1 && errno == EEXIST);
	REQUIRE(pwrite(fd, "x", 1, 10) == 1 && lseek(fd, 0, SEEK_CUR) == 5);
	REQUIRE(pread(fd, buffer, sizeof(buffer), 3) == 8);
	REQUIRE(memcmp(buffer, "lo\0\0\0\0\0x", 8) == 0);
	REQUIRE(lseek(fd, 20, SEEK_SET) == 20 && read(fd, buffer, 1) == 0);
	REQUIRE(fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_size == 11);
	REQUIRE(stat("/tmp", &other) == 0 && S_ISDIR(other.st_mode) && other.st_ino != 1);
	REQUIRE(ftruncate(fd, 2) == 0 && truncate(temporary, 4) == 0 && fsync(fd) == 0);
	REQUIRE(pread(fd, buffer, sizeof(buffer), 0) == 4 && memcmp(buffer, "he\0\0", 4) == 0);
	REQUIRE(chdir("/tmp") == 0 && getcwd(cwd, sizeof(cwd)) == cwd);
	REQUIRE(strcmp(cwd, "/tmp") == 0 && stat(temporary + 5, &other) == 0);
	REQUIRE(other.st_ino == info.st_ino && stat("../boot/libc.out", &other) == 0);
	REQUIRE(open("absent", O_RDONLY) == -1 && errno == ENOENT && close(fd) == 0);
	REQUIRE(chdir("..") == 0 && getcwd(cwd, sizeof(cwd)) == cwd && strcmp(cwd, "/") == 0);
	/* /dev: null, and the console under its device name with stdio's inode. */
	fd = open("/dev/null", O_RDWR | O_CREAT | O_TRUNC, 0666);
	REQUIRE(fd >= 0 && write(fd, "gone", 4) == 4 && read(fd, buffer, 4) == 0);
	REQUIRE(fstat(fd, &info) == 0 && S_ISCHR(info.st_mode) && !isatty(fd) && close(fd) == 0);
	fd = open("/dev/tty", O_RDWR);
	REQUIRE(fd >= 0 && isatty(fd) && fstat(fd, &info) == 0 && fstat(1, &other) == 0);
	REQUIRE(info.st_ino == other.st_ino && lseek(fd, 0, SEEK_CUR) == -1 && errno == ESPIPE);
	REQUIRE(write(fd, "libc: DEVTTY\n", 13) == 13 && close(fd) == 0);
	fd = open("/dev/console", O_WRONLY);
	REQUIRE(fd >= 0 && isatty(fd) && read(fd, buffer, 1) == -1 && errno == EBADF);
	REQUIRE(close(fd) == 0 && open("/dev/new", O_WRONLY | O_CREAT, 0666) == -1);
	REQUIRE(errno == EACCES && rmdir("/dev") == -1 && errno == EBUSY);
	/* ext2 on "/" is read-write: overwrite, create with a hole, fsync. The
	 * runner checks the files with e2fsck and debugfs after QEMU exits.
	 */
	fd = open("/hello.txt", O_RDWR);
	REQUIRE(fd >= 0 && read(fd, buffer, sizeof(buffer)) == 6);
	REQUIRE(memcmp(buffer + 2, "llo\n", 4) == 0 && fstat(fd, &info) == 0);
	REQUIRE(S_ISREG(info.st_mode) && (info.st_mode & 0777) == 0644);
	REQUIRE(pwrite(fd, "HE", 2, 0) == 2 && fsync(fd) == 0 && close(fd) == 0);
	REQUIRE(snprintf(temporary, sizeof(temporary), "/dir/o%d-%d", identifier, round) > 0);
	fd = open(temporary, O_WRONLY | O_CREAT | O_EXCL, 0644);
	REQUIRE(fd >= 0 && write(fd, "ext2-out\n", 9) == 9 && ftruncate(fd, 5000) == 0);
	REQUIRE(lseek(fd, 0, SEEK_END) == 5000 && write(fd, "!", 1) == 1);
	REQUIRE(fsync(fd) == 0 && close(fd) == 0);
	REQUIRE(open(temporary, O_WRONLY | O_CREAT | O_EXCL, 0644) == -1 && errno == EEXIST);
	REQUIRE(stat(temporary, &other) == 0 && other.st_size == 5001);
	/* Names: mkdir, rename across directories, a hard link, an open file
	 * outliving its name, rmdir through remove(). /tmp has no name changes.
	 */
	char name[32], target[32];

	REQUIRE(snprintf(name, sizeof(name), "/d%d-%d/", identifier, round) > 0);
	REQUIRE(mkdir(name, 0700) == 0 && mkdir(name, 0700) == -1 && errno == EEXIST);
	name[strlen(name) - 1] = '\0';
	REQUIRE(snprintf(target, sizeof(target), "/dir/D%d-%d", identifier, round) > 0);
	REQUIRE(rename(name, target) == 0 && stat(name, &other) == -1 && errno == ENOENT);
	REQUIRE(stat(target, &other) == 0 && S_ISDIR(other.st_mode));
	if (round == 0) { directories64(target); }
	REQUIRE(rmdir("/dir") == -1 && errno == ENOTEMPTY);
	/* A mounted-on directory is busy, whatever its own filesystem allows. */
	REQUIRE(rmdir("/boot") == -1 && errno == EBUSY);
	REQUIRE(rename("/boot", "/other") == -1 && errno == EBUSY);
	REQUIRE(snprintf(name, sizeof(name), "/l%d-%d", identifier, round) > 0);
	REQUIRE(link(temporary, name) == 0 && link(target, "/x") == -1 && errno == EPERM);
	REQUIRE(link(temporary, "/tmp/x") == -1 && errno == EXDEV);
	REQUIRE(rename(temporary, "/boot/x") == -1 && errno == EXDEV);
	REQUIRE(unlink("/tmp/x") == -1 && errno == ENOENT);
	REQUIRE(snprintf(name, sizeof(name), "%s/gone", target) > 0);
	fd = open(name, O_RDWR | O_CREAT | O_EXCL, 0644);
	REQUIRE(fd >= 0 && write(fd, "gone", 4) == 4 && unlink(name) == 0);
	REQUIRE(stat(name, &other) == -1 && errno == ENOENT);
	REQUIRE(pread(fd, buffer, 4, 0) == 4 && memcmp(buffer, "gone", 4) == 0 && close(fd) == 0);
	REQUIRE(mkdir(name, 0700) == 0 && remove(name) == 0);
	REQUIRE(stat(name, &other) == -1 && errno == ENOENT);
	REQUIRE(chdir("/dir") == 0 && stat("note.txt", &other) == 0 && other.st_size == 5);
	REQUIRE(stat("..", &other) == 0 && stat("/", &info) == 0);
	REQUIRE(other.st_ino == info.st_ino && chdir("/boot") == 0);
	/* fsync/fdatasync flush the device for any access mode; streams cannot. */
	reader = open("libc.out", O_RDONLY);
	REQUIRE(reader >= 0 && fsync(reader) == 0 && fdatasync(reader) == 0);
	REQUIRE(close(reader) == 0);
	REQUIRE(fsync(1) == -1 && errno == EINVAL);
	REQUIRE(fsync(99) == -1 && errno == EBADF);
	sync();
	if (round > 0) {
		char next[8];
		char *args[] = {"libcprobe", argv[1], next, NULL};
		char *env[] = {"MOWKOW_LIBC=static", NULL};

		REQUIRE(snprintf(next, sizeof(next), "%d", round - 1) > 0);
		REQUIRE(open("libc.txt", O_RDONLY) == 3 && lseek(3, 5, SEEK_SET) == 5);
		REQUIRE(open("libc.txt", O_RDONLY | O_CLOEXEC) == 4);
		REQUIRE(execve("absent", args, env) == -1 && errno == ENOENT);
		REQUIRE(execve("libc.txt", args, env) == -1 && errno == ENOEXEC);
		REQUIRE(lseek(3, 0, SEEK_CUR) == 5 && lseek(4, 0, SEEK_CUR) == 0);
		REQUIRE(initialized == (unsigned int) identifier && zeroed == (unsigned int) pid);
		REQUIRE(execve("/dir", args, env) == -1 && errno == EACCES);
		REQUIRE(execve("/hello.txt", args, env) == -1 && errno == EACCES);
		REQUIRE(chmod("/hello.txt", 0744) == 0 && execve("/hello.txt", args, env) == -1);
		REQUIRE(errno == ENOEXEC && chmod("/hello.txt", 0644) == 0);
		/* One round runs from ext2 by a relative path, the other from FAT. */
		if (round == 1) { REQUIRE(chdir("/dir") == 0); }
		execve(round == 1 ? "../bin/libcprobe" : "libcprobe", args, env);
		REQUIRE(0);
	}
	posix_signals64();
	terminal64();
	pseudo64();
	clocks64();
	maps64();
	users64();
	accounts64();
	files64();
	waits64();
	fork_probe64();
	REQUIRE(atexit(finished) == 0);
	printf("libc %d: WAIT\n", identifier);
	REQUIRE(fflush(stdout) == 0);
	errno = identifier == 1 ? EDOM : ERANGE;
	/* A blocking kernel read must preserve libc's TLS and thread-local errno. */
	REQUIRE(read(0, buffer, sizeof(buffer)) > 0);
	REQUIRE(errno == (identifier == 1 ? EDOM : ERANGE));
	REQUIRE(initialized == (unsigned int) identifier && zeroed == (unsigned int) pid);
	REQUIRE(strcmp(strerror(EIO), "입출력 오류입니다") == 0);
	REQUIRE(strcmp(strerror(EACCES), "접근 권한이 없습니다") == 0);
	REQUIRE(strcmp(strerror(-1), "알 수 없는 오류입니다") == 0);
	REQUIRE(strcmp(strsignal(SIGWINCH), "창 크기 변경") == 0);
	REQUIRE(strcmp(strsignal(-1), "알 수 없는 신호") == 0);
	REQUIRE(strcmp(gai_strerror(EAI_NONAME), "알 수 없는 이름 또는 서비스입니다") == 0);
	REQUIRE(strcmp(gai_strerror(-1), "알 수 없는 이름 확인 오류입니다") == 0);
	REQUIRE(errno == (identifier == 1 ? EDOM : ERANGE));
	REQUIRE(puts("libc: STDIO PASS") >= 0);
	printf("libc %d: PASS\n", identifier);
	return 37;
}
