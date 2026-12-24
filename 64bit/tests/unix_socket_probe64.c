/* Sockets between processes and threads; raw system calls, no libc. One mode per
 * run; tools/socket_regression64.py boots and drives it.
 */
#define PROBE64 "socket"
#include "unix_probe64.h"

#ifndef EXEC_LAUNCHER64
/* Three times what one direction holds. */
#define STREAM64 200000
#define POOR_STREAM64 100000
#define NAME64 "/tmp/probe.sock"

static unsigned char data64[8192];
/* One byte more than the largest datagram. */
static unsigned char large64[65508];
static volatile int handled64;

/* The compiler calls these for records. */
void *memset(void *target, int value, size_t size);
void *memcpy(void *target, const void *source, size_t size);
__attribute__((optimize("no-tree-loop-distribute-patterns")))
void *memset(void *target, int value, size_t size)
{
	for (size_t i = 0; i < size; i++) { ((unsigned char *) target)[i] = (unsigned char) value; }
	return target;
}
__attribute__((optimize("no-tree-loop-distribute-patterns")))
void *memcpy(void *target, const void *source, size_t size)
{
	for (size_t i = 0; i < size; i++) {
		((unsigned char *) target)[i] = ((const unsigned char *) source)[i];
	}
	return target;
}

static int64_t io64(uint64_t number, int fd, void *buffer, size_t size)
{
	return call64(number, (uintptr_t) fd, (uintptr_t) buffer, size, 0);
}

static int64_t shut64(int fd) { return call64(UNIX64_SYS_CLOSE, (uintptr_t) fd, 0, 0, 0); }
static void close64(int fd) { EXPECT64(shut64(fd), 0); }
static int64_t fork64(void) { return call64(UNIX64_SYS_FORK, 0, 0, 0, 0); }

static uint64_t now64(void)
{
	struct UNIX_TIMESPEC64 time;

	EXPECT64(call64(UNIX64_SYS_CLOCK_GET, (uintptr_t) &time, 0, 0, 0), 0);
	return (uint64_t) time.seconds * 1000 + (uint64_t) time.nanoseconds / 1000000;
}

static void sleep64(int milliseconds)
{
	(void) call64(UNIX64_SYS_POLL, 0, 0, (uintptr_t) milliseconds, 0);
}

static void reap64(int64_t pid, int expected)
{
	int32_t status = -1;

	EXPECT64(pid > 0, 1);
	EXPECT64(call64(UNIX64_SYS_WAITPID, (uintptr_t) pid, (uintptr_t) &status, 0, 0), pid);
	EXPECT64(status, expected);
}

static int64_t transfer64(uint64_t number, int fd, void *buffer, size_t size, uint32_t flags)
{
	struct UNIX_MESSAGE64 message = {.buffer = (uintptr_t) buffer, .size = size};

	return call64(number, (uintptr_t) fd, (uintptr_t) &message, flags, 0);
}

static int64_t send64(int fd, const void *buffer, size_t size, uint32_t flags)
{
	return transfer64(UNIX64_SYS_SEND, fd, (void *) (uintptr_t) buffer, size, flags);
}

static int64_t receive64(int fd, void *buffer, size_t size, uint32_t flags)
{
	return transfer64(UNIX64_SYS_RECEIVE, fd, buffer, size, flags);
}

static int64_t option64(int fd, unsigned int option, int64_t *value, int writing)
{
	return call64(UNIX64_SYS_SOCKET_OPTION, (uintptr_t) fd, option, (uintptr_t) value,
		(uintptr_t) writing);
}

static void set_option64(int fd, unsigned int option, int64_t value)
{
	EXPECT64(option64(fd, option, &value, 1), 0);
}

static int64_t get_option64(int fd, unsigned int option)
{
	int64_t value = -1;

	EXPECT64(option64(fd, option, &value, 0), 0);
	return value;
}

static int poll64(int fd, int events, int timeout)
{
	struct UNIX_POLL64 entry = {.fd = fd, .events = (int16_t) events};
	int64_t count = call64(UNIX64_SYS_POLL, (uintptr_t) &entry, 1, (uintptr_t) timeout, 0);

	EXPECT64(count, entry.results != 0);
	return entry.results;
}

static struct UNIX_ADDRESS64 local64(const char *path)
{
	struct UNIX_ADDRESS64 address = {.family = UNIX64_AF_LOCAL};

	for (size_t i = 0; path[i] != '\0'; i++) { address.path[i] = path[i]; }
	return address;
}

static int64_t name64(uint64_t number, int fd, const struct UNIX_ADDRESS64 *address)
{
	return call64(number, (uintptr_t) fd, (uintptr_t) address, 0, 0);
}

static int same64(const char *a, const char *b)
{
	while (*a != '\0' && *a == *b) { a++; b++; }
	return *a == *b;
}

#define ADDRESS64(a, b, c, d) ((uint32_t) (a) | (b) << 8 | (c) << 16 | (uint32_t) (d) << 24)
#define LOOPBACK64 ADDRESS64(127, 0, 0, 1)
/* What QEMU's user network shows the guest of the host. */
#define HOST64 ADDRESS64(10, 0, 2, 2)
/* On the same network, but absent. */
#define NOBODY64 ADDRESS64(10, 0, 2, 99)

static uint16_t swap64(uint16_t port) { return (uint16_t) (port << 8 | port >> 8); }

static struct UNIX_ADDRESS64 inet64(uint32_t ip, uint16_t port)
{
	return (struct UNIX_ADDRESS64) {
		.family = UNIX64_AF_INET, .port = swap64(port), .address = ip
	};
}

static int64_t raw_inet64(uint64_t type)
{
	return call64(UNIX64_SYS_SOCKET, UNIX64_AF_INET, type, 0, 0);
}

static int inet_socket64(uint64_t type)
{
	int64_t fd = raw_inet64(type);

	EXPECT64(fd >= 3, 1);
	return (int) fd;
}

static int64_t inet_call64(uint64_t number, int fd, uint32_t ip, uint16_t port)
{
	struct UNIX_ADDRESS64 address = inet64(ip, port);

	return name64(number, fd, &address);
}

static struct UNIX_ADDRESS64 get_name64(int fd, uint64_t peer)
{
	struct UNIX_ADDRESS64 address;

	EXPECT64(call64(UNIX64_SYS_SOCKET_NAME, (uintptr_t) fd, (uintptr_t) &address, peer, 0), 0);
	EXPECT64(address.family, UNIX64_AF_INET);
	return address;
}

static int64_t send_to64(int fd, const void *buffer, size_t size, uint32_t ip, uint16_t port)
{
	struct UNIX_MESSAGE64 message = {
		.buffer = (uintptr_t) buffer, .size = size, .address = inet64(ip, port),
	};

	return call64(UNIX64_SYS_SEND, (uintptr_t) fd, (uintptr_t) &message, 0, 0);
}

static int64_t raw_socket64(uint64_t type)
{
	return call64(UNIX64_SYS_SOCKET, UNIX64_AF_LOCAL, type, 0, 0);
}

static int socket64(void)
{
	int64_t fd = raw_socket64(UNIX64_SOCK_STREAM);

	EXPECT64(fd >= 3, 1);
	return (int) fd;
}

static void pair64(int32_t *fds)
{
	EXPECT64(call64(UNIX64_SYS_SOCKETPAIR, UNIX64_AF_LOCAL, UNIX64_SOCK_STREAM, 0,
		(uintptr_t) fds), 0);
}

static int64_t accept64(int fd, struct UNIX_ADDRESS64 *peer, uint64_t flags)
{
	return call64(UNIX64_SYS_ACCEPT, (uintptr_t) fd, (uintptr_t) peer, flags, 0);
}

static int64_t shutdown64(int fd, int how)
{
	return call64(UNIX64_SYS_SHUTDOWN, (uintptr_t) fd, (uintptr_t) how, 0, 0);
}

static int listener64(const char *path, int backlog)
{
	struct UNIX_ADDRESS64 address = local64(path);
	int fd = socket64();

	EXPECT64(name64(UNIX64_SYS_BIND, fd, &address), 0);
	EXPECT64(call64(UNIX64_SYS_LISTEN, (uintptr_t) fd, (uintptr_t) backlog, 0, 0), 0);
	return fd;
}

static int64_t connect64(int fd, const char *path)
{
	struct UNIX_ADDRESS64 address = local64(path);

	return name64(UNIX64_SYS_CONNECT, fd, &address);
}

static void unlink64(const char *path)
{
	EXPECT64(call64(UNIX64_SYS_UNLINK, (uintptr_t) path, 0, 0, 0), 0);
}

static void handler64(int number) { (void) number; handled64++; }
void signal_restorer64(void);
__asm__ (".text\nsignal_restorer64:\n"
#ifdef __aarch64__
	"mov x8, #0x114\nsvc #0\nbrk #0\n");
#else
	"mov $0x114, %eax\nint $0x80\nud2\n");
#endif

static void act64(unsigned int number, uintptr_t handler, uint32_t flags)
{
	struct UNIX_SIGACTION64 action = {handler, (uintptr_t) signal_restorer64, 0, flags};

	EXPECT64(call64(UNIX64_SYS_SIGACTION, number, (uintptr_t) &action, 0, 0), 0);
}

static void ignore_broken64(void) { act64(UNIX64_SIGPIPE, UNIX64_SIG_IGN, 0); }

static unsigned char stream64(uint32_t i) { return (unsigned char) (i * 7 + i / 251); }

static void produce64(int fd, uint32_t total, size_t step)
{
	uint32_t at = 0;

	while (at < total) {
		size_t size = total - at < step ? total - at : step;
		int64_t count;

		for (size_t i = 0; i < size; i++) { data64[i] = stream64(at + (uint32_t) i); }
		count = send64(fd, data64, size, 0);
		EXPECT64(count, (int64_t) size);
		at += (uint32_t) count;
	}
}

static void consume64(int fd, uint32_t total, size_t step)
{
	uint32_t at = 0;
	int64_t count;

	while ((count = receive64(fd, data64, step, 0)) > 0) {
		for (int64_t i = 0; i < count; i++, at++) {
			if (data64[i] != stream64(at)) { EXPECT64(at, -1); }
		}
	}
	EXPECT64(count, 0);
	EXPECT64(at, total);
}

/* One connected pair: flags, half close, both directions at once, stat. */
static void streams64(void)
{
	struct UNIX_ADDRESS64 address;
	struct UNIX_STAT64 stat;
	int32_t fds[2];
	int64_t pid;

	pair64(fds);
	EXPECT64(call64(UNIX64_SYS_FSTAT, (uintptr_t) fds[0], (uintptr_t) &stat, 0, 0), 0);
	EXPECT64(stat.mode & UNIX64_S_IFMT, UNIX64_S_IFSOCK);
	EXPECT64(call64(UNIX64_SYS_SEEK, (uintptr_t) fds[0], 0, 0, 0), -29);
	EXPECT64(get_option64(fds[0], UNIX64_SO_TYPE), UNIX64_SOCK_STREAM);
	EXPECT64(get_option64(fds[0], UNIX64_SO_DOMAIN), UNIX64_AF_LOCAL);
	EXPECT64(get_option64(fds[0], UNIX64_SO_ERROR), 0);
	EXPECT64(option64(fds[0], 99, (int64_t *) &stat, 0), -92);
	EXPECT64(option64(fds[0], UNIX64_SO_TYPE, (int64_t *) &stat, 1), -92);
	EXPECT64(call64(UNIX64_SYS_SOCKET_NAME, (uintptr_t) fds[0], (uintptr_t) &address, 1, 0), 0);
	EXPECT64(address.family, UNIX64_AF_LOCAL);
	EXPECT64(address.path[0], 0);

	EXPECT64(receive64(fds[0], data64, 1, UNIX64_MSG_DONTWAIT), -11);
	EXPECT64(poll64(fds[0], UNIX64_POLLIN | UNIX64_POLLOUT, 0), UNIX64_POLLOUT);
	EXPECT64(io64(UNIX64_SYS_WRITE, fds[1], "hello", 5), 5);
	EXPECT64(poll64(fds[0], UNIX64_POLLIN | UNIX64_POLLOUT, 0), UNIX64_POLLIN | UNIX64_POLLOUT);
	EXPECT64(receive64(fds[0], data64, 3, UNIX64_MSG_PEEK), 3);
	EXPECT64(receive64(fds[0], data64, 100, UNIX64_MSG_PEEK), 5);
	EXPECT64(data64[4], 'o');
	EXPECT64(io64(UNIX64_SYS_READ, fds[0], data64, 100), 5);
	EXPECT64(data64[0], 'h');
	EXPECT64(receive64(fds[0], data64, 1, 0x1000), -95);
	EXPECT64(send64(fds[0], "x", 1, 0x1000), -95);
	EXPECT64(call64(UNIX64_SYS_RECEIVE, (uintptr_t) fds[0], 0, 0, 0), -14);

	/* WAITALL takes pieces until it has everything, or the end. */
	pid = fork64();
	if (pid == 0) {
		EXPECT64(send64(fds[1], "ab", 2, 0), 2);
		sleep64(50);
		EXPECT64(send64(fds[1], "cd", 2, 0), 2);
		stop64(0);
	}
	EXPECT64(receive64(fds[0], data64, 4, UNIX64_MSG_WAITALL), 4);
	EXPECT64(data64[3], 'd');
	reap64(pid, 0);

	/* A limit on waiting, and none lost on a wait that ends well. */
	set_option64(fds[0], UNIX64_SO_RECEIVE_TIMEOUT, 100);
	EXPECT64(get_option64(fds[0], UNIX64_SO_RECEIVE_TIMEOUT), 100);
	uint64_t start = now64();

	EXPECT64(receive64(fds[0], data64, 1, 0), -11);
	EXPECT64(now64() - start >= 100 && now64() - start < 1000, 1);
	set_option64(fds[0], UNIX64_SO_RECEIVE_TIMEOUT, 0);
	set_option64(fds[0], UNIX64_SO_SEND_TIMEOUT, 100);
	for (int i = 0; i < 16; i++) { EXPECT64(send64(fds[0], data64, 4096, 0), 4096); }
	EXPECT64(send64(fds[0], data64, 1, 0), -11);
	EXPECT64(poll64(fds[0], UNIX64_POLLOUT, 0), 0);
	for (int i = 0; i < 16; i++) { EXPECT64(receive64(fds[1], data64, 4096, 0), 4096); }
	set_option64(fds[0], UNIX64_SO_SEND_TIMEOUT, 0);

	/* The end of one direction leaves the other. */
	EXPECT64(shutdown64(fds[0], 3), -22);
	EXPECT64(shutdown64(fds[0], UNIX64_SHUT_WRITE), 0);
	EXPECT64(receive64(fds[1], data64, 1, 0), 0);
	EXPECT64(poll64(fds[1], UNIX64_POLLIN | UNIX64_POLLOUT, 0), UNIX64_POLLIN | UNIX64_POLLOUT);
	EXPECT64(send64(fds[0], "x", 1, UNIX64_MSG_NOSIGNAL), -32);
	EXPECT64(send64(fds[1], "back", 4, 0), 4);
	EXPECT64(receive64(fds[0], data64, 100, 0), 4);
	close64(fds[1]);
	EXPECT64(receive64(fds[0], data64, 1, 0), 0);
	EXPECT64(poll64(fds[0], 0, 0), UNIX64_POLLHUP);
	close64(fds[0]);

	/* A socket shut both ways holds what it was made of until it is closed. */
	int32_t next[2];

	pair64(fds);
	EXPECT64(shutdown64(fds[0], UNIX64_SHUT_BOTH), 0);
	close64(fds[1]);
	pair64(next);
	close64(fds[0]);
	EXPECT64(send64(next[0], "ab", 2, 0), 2);
	EXPECT64(receive64(next[1], data64, 100, 0), 2);
	EXPECT64(send64(next[1], "c", 1, 0), 1);
	EXPECT64(receive64(next[0], data64, 100, 0), 1);
	close64(next[0]);
	close64(next[1]);

	/* Without NOSIGNAL it kills. */
	pid = fork64();
	if (pid == 0) {
		pair64(fds);
		close64(fds[1]);
		(void) send64(fds[0], "x", 1, 0);
		stop64(0);
	}
	reap64(pid, UNIX64_SIGPIPE);

	/* Both directions at once, more than either holds. */
	pair64(fds);
	pid = fork64();
	if (pid == 0) {
		close64(fds[0]);
		int64_t reader = fork64();

		if (reader == 0) { consume64(fds[1], STREAM64, 3000); stop64(0); }
		produce64(fds[1], STREAM64, 5000);
		EXPECT64(shutdown64(fds[1], UNIX64_SHUT_WRITE), 0);
		reap64(reader, 0);
		stop64(0);
	}
	close64(fds[1]);
	int64_t writer = fork64();

	if (writer == 0) {
		produce64(fds[0], STREAM64, 8192);
		EXPECT64(shutdown64(fds[0], UNIX64_SHUT_WRITE), 0);
		stop64(0);
	}
	consume64(fds[0], STREAM64, 8192);
	reap64(writer, 0);
	reap64(pid, 0);
	close64(fds[0]);
}

/* Names, refusals, the queue of a listener and what its end does. */
static void names64(void)
{
	struct UNIX_ADDRESS64 address = local64(NAME64), peer;
	struct UNIX_STAT64 stat;
	int server = socket64(), client, other;
	int64_t accepted, pid;

	EXPECT64(call64(UNIX64_SYS_LISTEN, (uintptr_t) server, 1, 0, 0), -22);
	EXPECT64(accept64(server, NULL, 0), -22);
	EXPECT64(receive64(server, data64, 1, 0), -107);
	EXPECT64(shutdown64(server, 0), -107);
	EXPECT64(poll64(server, UNIX64_POLLIN | UNIX64_POLLOUT, 0), UNIX64_POLLOUT | UNIX64_POLLHUP);
	EXPECT64(connect64(server, NAME64), -2);
	EXPECT64(name64(UNIX64_SYS_BIND, server, &address), 0);
	EXPECT64(name64(UNIX64_SYS_BIND, server, &address), -22);
	EXPECT64(call64(UNIX64_SYS_STAT, (uintptr_t) NAME64, (uintptr_t) &stat, 0, 0), 0);
	EXPECT64(stat.mode, UNIX64_S_IFSOCK | 0755);
	EXPECT64(call64(UNIX64_SYS_OPEN, (uintptr_t) NAME64, 0, 0, 0), -6);
	client = socket64();
	EXPECT64(name64(UNIX64_SYS_BIND, client, &address), -98);
	address = local64("/nowhere.sock");
	EXPECT64(name64(UNIX64_SYS_BIND, client, &address), -95);
	address.family = 77;
	EXPECT64(name64(UNIX64_SYS_BIND, client, &address), -97);
	address = local64("/tmp/x");
	address.path[UNIX64_ADDRESS_PATH - 1] = 'x';
	EXPECT64(name64(UNIX64_SYS_BIND, client, &address), -22);
	/* A socket file whose socket does not listen, and a file that is none. */
	EXPECT64(connect64(client, NAME64), -111);
	EXPECT64(connect64(client, "/dev/null"), -111);
	EXPECT64(connect64(client, "/seed"), -111);
	EXPECT64(connect64(client, "/nowhere"), -2);

	EXPECT64(call64(UNIX64_SYS_LISTEN, (uintptr_t) server, 2, 0, 0), 0);
	EXPECT64(get_option64(server, UNIX64_SO_LISTENING), 1);
	EXPECT64(poll64(server, UNIX64_POLLIN, 0), 0);
	EXPECT64(connect64(client, NAME64), 0);
	EXPECT64(connect64(client, NAME64), -106);
	EXPECT64(poll64(server, UNIX64_POLLIN, 0), UNIX64_POLLIN);
	/* What is sent before the ACCEPT is not lost. */
	EXPECT64(send64(client, "early", 5, 0), 5);
	accepted = accept64(server, &peer, UNIX64_SOCK_CLOEXEC);
	EXPECT64(accepted >= 3, 1);
	EXPECT64(call64(UNIX64_SYS_FCNTL, (uintptr_t) accepted, UNIX64_F_GETFD, 0, 0), 1);
	EXPECT64(peer.family, UNIX64_AF_LOCAL);
	EXPECT64(peer.path[0], 0);
	EXPECT64(receive64((int) accepted, data64, 100, 0), 5);
	EXPECT64(call64(UNIX64_SYS_SOCKET_NAME, (uintptr_t) client, (uintptr_t) &peer, 1, 0), 0);
	EXPECT64(same64(peer.path, NAME64), 1);
	EXPECT64(call64(UNIX64_SYS_SOCKET_NAME, (uintptr_t) accepted, (uintptr_t) &peer, 0, 0), 0);
	EXPECT64(same64(peer.path, NAME64), 1);
	close64(client);
	EXPECT64(receive64((int) accepted, data64, 1, 0), 0);
	close64((int) accepted);

	/* The queue has two places; the third waits for ACCEPT. */
	int queued[2];

	for (int i = 0; i < 2; i++) {
		queued[i] = socket64();
		EXPECT64(connect64(queued[i], NAME64), 0);
	}
	other = (int) raw_socket64(UNIX64_SOCK_STREAM | UNIX64_SOCK_NONBLOCK);
	EXPECT64(connect64(other, NAME64), -11);
	pid = fork64();
	if (pid == 0) {
		client = socket64();
		EXPECT64(connect64(client, NAME64), 0);
		EXPECT64(send64(client, "third", 5, 0), 5);
		stop64(0);
	}
	sleep64(50);
	for (int i = 0; i < 3; i++) {
		accepted = accept64(server, NULL, 0);
		EXPECT64(accepted >= 3, 1);
		if (i == 2) { EXPECT64(receive64((int) accepted, data64, 100, 0), 5); }
		close64((int) accepted);
	}
	reap64(pid, 0);
	for (int i = 0; i < 2; i++) { close64(queued[i]); }

	/* Its end refuses who waits in it and who waits for it. */
	for (int i = 0; i < 2; i++) {
		queued[i] = socket64();
		EXPECT64(connect64(queued[i], NAME64), 0);
	}
	pid = fork64();
	if (pid == 0) {
		close64(server);
		client = socket64();
		EXPECT64(connect64(client, NAME64), -111);
		stop64(0);
	}
	sleep64(50);
	close64(server);
	reap64(pid, 0);
	EXPECT64(receive64(queued[0], data64, 1, 0), 0);
	EXPECT64(send64(queued[1], "x", 1, UNIX64_MSG_NOSIGNAL), -32);
	for (int i = 0; i < 2; i++) { close64(queued[i]); }
	EXPECT64(connect64(other, NAME64), -111);
	close64(other);

	/* The name outlives the socket until it is removed, and may come back. */
	server = socket64();
	address = local64(NAME64);
	EXPECT64(name64(UNIX64_SYS_BIND, server, &address), -98);
	unlink64(NAME64);
	EXPECT64(name64(UNIX64_SYS_BIND, server, &address), 0);
	close64(server);

	/* Connecting takes write permission. */
	server = listener64("/tmp/mine.sock", 5);
	pid = fork64();
	if (pid == 0) {
		EXPECT64(call64(UNIX64_SYS_SET_IDS, UNIX64_IDS_USER, 1000, 1000, 1000), 0);
		EXPECT64(connect64(socket64(), "/tmp/mine.sock"), -13);
		stop64(0);
	}
	reap64(pid, 0);
	EXPECT64(call64(UNIX64_SYS_CHMOD, (uintptr_t) "/tmp/mine.sock", 0777, 0, 0), 0);
	pid = fork64();
	if (pid == 0) {
		EXPECT64(call64(UNIX64_SYS_SET_IDS, UNIX64_IDS_USER, 1000, 1000, 1000), 0);
		EXPECT64(connect64(socket64(), "/tmp/mine.sock"), 0);
		stop64(0);
	}
	reap64(pid, 0);
	close64(server);
	unlink64("/tmp/mine.sock");
	unlink64(NAME64);
}

/* Signals during every kind of wait. */
static void interrupts64(void)
{
	int64_t self = call64(UNIX64_SYS_GETPID, 0, 0, 0, 0);
	int server = listener64(NAME64, 1);
	int32_t fds[2];

	pair64(fds);
	for (int again = 0; again < 2; again++) {
		handled64 = 0;
		act64(UNIX64_SIGUSR1, (uintptr_t) handler64, again ? UNIX64_SA_RESTART : 0);
		int64_t pid = fork64();

		if (pid == 0) {
			for (int i = 0; i < 2; i++) {
				sleep64(100);
				EXPECT64(call64(UNIX64_SYS_KILL, (uintptr_t) self, UNIX64_SIGUSR1, 0, 0), 0);
				sleep64(100);
				if (!again) { continue; }
				if (i == 0) {
					EXPECT64(connect64(socket64(), NAME64), 0);
				} else {
					EXPECT64(send64(fds[1], "x", 1, 0), 1);
				}
			}
			stop64(0);
		}
		int64_t accepted = accept64(server, NULL, 0);

		EXPECT64(again ? accepted >= 3 : accepted, again ? 1 : -4);
		EXPECT64(handled64, 1);
		EXPECT64(receive64(fds[0], data64, 1, 0), again ? 1 : -4);
		EXPECT64(handled64, 2);
		reap64(pid, 0);
		if (again) { close64((int) accepted); }
	}
	close64(fds[0]);
	close64(fds[1]);
	close64(server);
	unlink64(NAME64);
}

/* Every table empties again, whatever ran out first. */
static void exhaust64(void)
{
	int server = listener64(NAME64, 16);

	for (int round = 0; round < 8; round++) {
		int64_t children[3];

		for (int i = 0; i < 3; i++) {
			children[i] = fork64();
			if (children[i] != 0) { continue; }
			int64_t status;
			int32_t fds[2];
			int count = 0;

			do {
				status = call64(UNIX64_SYS_SOCKETPAIR, UNIX64_AF_LOCAL,
					UNIX64_SOCK_STREAM, 0, (uintptr_t) fds);
				count += status == 0;
			} while (status == 0);
			EXPECT64(status == -23 || status == -24, 1);
			EXPECT64(count > 0, 1);
			sleep64(50);
			stop64(0);
		}
		for (int i = 0; i < 3; i++) { reap64(children[i], 0); }
	}
	/* No descriptor for ACCEPT: the connection stays. */
	int client = socket64(), last = -1;
	int64_t fd;

	EXPECT64(connect64(client, NAME64), 0);
	while ((fd = call64(UNIX64_SYS_FCNTL, 0, UNIX64_F_DUPFD, 0, 0)) >= 0) { last = (int) fd; }
	EXPECT64(fd, -24);
	EXPECT64(accept64(server, NULL, 0), -24);
	EXPECT64(raw_socket64(UNIX64_SOCK_STREAM), -24);
	close64(last);
	EXPECT64(accept64(server, NULL, 0), last);
	EXPECT64(send64(client, "x", 1, 0), 1);
	EXPECT64(receive64(last, data64, 1, 0), 1);
	for (int i = 3; i < 32; i++) { (void) shut64(i); }
	unlink64(NAME64);
}

/* Threads: what waits on a descriptor keeps its socket, and SHUTDOWN wakes it. */
static char stack64[4][16384] __attribute__((aligned(16)));
static unsigned char tls64[4][64] __attribute__((aligned(64)));
static int32_t shared64[2], ended64[4], server64;
static volatile int64_t results64[4];

static void thread64(int index, void (*entry)(uintptr_t))
{
	ended64[index] = 0;
	results64[index] = -1000;
	EXPECT64(call64(UNIX64_SYS_THREAD_CREATE, (uintptr_t) entry,
		(uintptr_t) stack64[index] + sizeof(stack64[index]), (uintptr_t) tls64[index],
		(uintptr_t) index) > 0, 1);
}

static void join64(int index)
{
	while (__atomic_load_n(&ended64[index], __ATOMIC_ACQUIRE) == 0) {
		(void) call64(UNIX64_SYS_FUTEX_WAIT, (uintptr_t) &ended64[index], 0, 0, 0);
	}
}

static void leave64(uintptr_t index)
{
	(void) call64(UNIX64_SYS_THREAD_EXIT, (uintptr_t) &ended64[index], 0, 0, 0);
	__builtin_trap();
}

static void receiver64(uintptr_t index)
{
	unsigned char byte = 0;
	int64_t result = receive64(shared64[0], &byte, 1, 0);

	results64[index] = result == 1 ? byte : result;
	leave64(index);
}

static void acceptor64(uintptr_t index)
{
	results64[index] = accept64(server64, NULL, 0);
	leave64(index);
}

static void sender64(uintptr_t index)
{
	static unsigned char zeros[4096];
	int64_t result;

	do {
		result = send64(shared64[0], zeros, sizeof(zeros), UNIX64_MSG_NOSIGNAL);
	} while (result > 0);
	results64[index] = result;
	leave64(index);
}

static void races64(void)
{
	for (int round = 0; round < 20; round++) {
		int32_t fds[2];

		/* Closed under a reader: it still gets the byte, and nobody else's. */
		pair64(shared64);
		thread64(0, receiver64);
		sleep64(20);
		close64(shared64[0]);
		pair64(fds);
		EXPECT64(send64(fds[1], "z", 1, 0), 1);
		EXPECT64(send64(shared64[1], "a", 1, 0), 1);
		join64(0);
		EXPECT64(results64[0], 'a');
		/* The reader was the last to hold it. */
		EXPECT64(send64(shared64[1], "a", 1, UNIX64_MSG_NOSIGNAL), -32);
		close64(shared64[1]);
		close64(fds[0]);
		close64(fds[1]);

		/* Shut down under a reader and under a writer. */
		pair64(shared64);
		thread64(0, receiver64);
		thread64(1, sender64);
		sleep64(20);
		EXPECT64(shutdown64(shared64[0], UNIX64_SHUT_BOTH), 0);
		join64(0);
		join64(1);
		EXPECT64(results64[0], 0);
		EXPECT64(results64[1], -32);
		close64(shared64[0]);
		close64(shared64[1]);

		/* One connection, two that accept: one gets it, the other the next. */
		server64 = listener64(NAME64, 4);
		thread64(0, acceptor64);
		thread64(1, acceptor64);
		sleep64(20);
		fds[0] = socket64();
		EXPECT64(connect64(fds[0], NAME64), 0);
		sleep64(20);
		EXPECT64((results64[0] == -1000) + (results64[1] == -1000), 1);
		fds[1] = socket64();
		EXPECT64(connect64(fds[1], NAME64), 0);
		join64(0);
		join64(1);
		EXPECT64(results64[0] >= 3 && results64[1] >= 3 && results64[0] != results64[1], 1);
		for (int i = 0; i < 2; i++) { close64((int) results64[i]); close64(fds[i]); }
		close64(server64);
		unlink64(NAME64);
	}
}

static int serve64(uint16_t port, int backlog)
{
	int fd = inet_socket64(UNIX64_SOCK_STREAM);

	set_option64(fd, UNIX64_SO_REUSE_ADDRESS, 1);
	EXPECT64(inet_call64(UNIX64_SYS_BIND, fd, 0, port), 0);
	EXPECT64(call64(UNIX64_SYS_LISTEN, (uintptr_t) fd, (uintptr_t) backlog, 0, 0), 0);
	return fd;
}

/* A connected pair over 127.0.0.1. */
static void inet_pair64(int32_t *fds)
{
	int server = serve64(0, 1);
	uint16_t port = swap64(get_name64(server, 0).port);

	fds[0] = inet_socket64(UNIX64_SOCK_STREAM);
	EXPECT64(inet_call64(UNIX64_SYS_CONNECT, fds[0], LOOPBACK64, port), 0);
	fds[1] = (int32_t) accept64(server, NULL, 0);
	EXPECT64(fds[1] >= 3, 1);
	close64(server);
}

/* TCP on this machine only. */
static void loopback64(void)
{
	struct UNIX_ADDRESS64 mine, theirs;
	int32_t fds[2];
	int server, client, other;
	int64_t accepted, pid;

	EXPECT64(call64(UNIX64_SYS_SOCKET, UNIX64_AF_INET, 3, 0, 0), -94);
	EXPECT64(call64(UNIX64_SYS_SOCKET, UNIX64_AF_INET, UNIX64_SOCK_STREAM, 17, 0), -93);
	EXPECT64(call64(UNIX64_SYS_SOCKET, 10, UNIX64_SOCK_STREAM, 0, 0), -97);
	EXPECT64(call64(UNIX64_SYS_SOCKETPAIR, UNIX64_AF_INET, UNIX64_SOCK_STREAM, 0,
		(uintptr_t) fds), -95);
	server = inet_socket64(UNIX64_SOCK_STREAM);
	EXPECT64(poll64(server, UNIX64_POLLIN | UNIX64_POLLOUT, 0), UNIX64_POLLOUT | UNIX64_POLLHUP);
	EXPECT64(receive64(server, data64, 1, 0), -107);
	EXPECT64(send64(server, "x", 1, UNIX64_MSG_NOSIGNAL), -107);
	EXPECT64(inet_call64(UNIX64_SYS_BIND, server, ADDRESS64(1, 2, 3, 4), 7000), -99);
	EXPECT64(inet_call64(UNIX64_SYS_BIND, server, 0, 7000), 0);
	EXPECT64(inet_call64(UNIX64_SYS_BIND, server, 0, 7001), -22);
	EXPECT64(swap64(get_name64(server, 0).port), 7000);
	client = inet_socket64(UNIX64_SOCK_STREAM);
	EXPECT64(inet_call64(UNIX64_SYS_BIND, client, 0, 7000), -98);
	/* Nobody listens; the same socket may try again. */
	for (int i = 0; i < 3; i++) {
		EXPECT64(inet_call64(UNIX64_SYS_CONNECT, client, LOOPBACK64, 7000), -111);
	}
	EXPECT64(get_name64(client, 0).port, 0);
	EXPECT64(call64(UNIX64_SYS_LISTEN, (uintptr_t) server, 2, 0, 0), 0);
	EXPECT64(call64(UNIX64_SYS_LISTEN, (uintptr_t) server, 3, 0, 0), 0);
	EXPECT64(inet_call64(UNIX64_SYS_CONNECT, server, LOOPBACK64, 7000), -22);
	EXPECT64(inet_call64(UNIX64_SYS_CONNECT, client, LOOPBACK64, 7000), 0);
	EXPECT64(inet_call64(UNIX64_SYS_CONNECT, client, LOOPBACK64, 7000), -106);
	EXPECT64(poll64(server, UNIX64_POLLIN, 1000), UNIX64_POLLIN);
	EXPECT64(send64(client, "early", 5, 0), 5);
	accepted = accept64(server, &theirs, UNIX64_SOCK_NONBLOCK);
	EXPECT64(accepted >= 3, 1);
	mine = get_name64(client, 0);
	EXPECT64(mine.port, theirs.port);
	EXPECT64(theirs.address, LOOPBACK64);
	EXPECT64(swap64(get_name64((int) accepted, 0).port), 7000);
	EXPECT64(get_name64((int) accepted, 1).port, mine.port);
	EXPECT64(poll64((int) accepted, UNIX64_POLLIN, 1000), UNIX64_POLLIN);
	EXPECT64(receive64((int) accepted, data64, 2, UNIX64_MSG_PEEK), 2);
	EXPECT64(receive64((int) accepted, data64, 100, 0), 5);
	EXPECT64(receive64((int) accepted, data64, 100, 0), -11);
	/* Options take effect or are refused. */
	EXPECT64(get_option64(client, UNIX64_SO_NO_DELAY), 0);
	set_option64(client, UNIX64_SO_NO_DELAY, 5);
	EXPECT64(get_option64(client, UNIX64_SO_NO_DELAY), 1);
	EXPECT64(get_option64(client, UNIX64_SO_SEND_BUFFER) > 0, 1);
	EXPECT64(get_option64(client, UNIX64_SO_DOMAIN), UNIX64_AF_INET);
	/* One direction ends, the other goes on. */
	EXPECT64(shutdown64(client, UNIX64_SHUT_WRITE), 0);
	EXPECT64(poll64((int) accepted, UNIX64_POLLIN, 1000), UNIX64_POLLIN);
	EXPECT64(receive64((int) accepted, data64, 1, 0), 0);
	EXPECT64(send64((int) accepted, "late", 4, 0), 4);
	EXPECT64(receive64(client, data64, 4, UNIX64_MSG_WAITALL), 4);
	EXPECT64(send64(client, "x", 1, UNIX64_MSG_NOSIGNAL), -32);
	close64((int) accepted);
	EXPECT64(receive64(client, data64, 1, 0), 0);
	EXPECT64(poll64(client, 0, 0), UNIX64_POLLHUP);
	close64(client);

	/* Unread data turns a close into a reset. */
	inet_pair64(fds);
	EXPECT64(send64(fds[0], "lost", 4, 0), 4);
	EXPECT64(poll64(fds[1], UNIX64_POLLIN, 1000), UNIX64_POLLIN);
	close64(fds[1]);
	EXPECT64(poll64(fds[0], 0, 1000), UNIX64_POLLERR | UNIX64_POLLHUP);
	EXPECT64(get_option64(fds[0], UNIX64_SO_ERROR), 104);
	EXPECT64(get_option64(fds[0], UNIX64_SO_ERROR), 0);
	EXPECT64(receive64(fds[0], data64, 1, 0), 0);
	pid = fork64();
	if (pid == 0) {
		(void) send64(fds[0], "x", 1, 0);
		stop64(0);
	}
	reap64(pid, UNIX64_SIGPIPE);
	close64(fds[0]);

	/* Its last connections keep a port only from those without REUSE_ADDRESS. */
	client = inet_socket64(UNIX64_SOCK_STREAM);
	EXPECT64(inet_call64(UNIX64_SYS_CONNECT, client, LOOPBACK64, 7000), 0);
	accepted = accept64(server, NULL, 0);
	close64((int) accepted);
	EXPECT64(receive64(client, data64, 1, 0), 0);
	close64(client);
	close64(server);
	EXPECT64(inet_call64(UNIX64_SYS_CONNECT, other = inet_socket64(UNIX64_SOCK_STREAM),
		LOOPBACK64, 7000), -111);
	EXPECT64(inet_call64(UNIX64_SYS_BIND, other, 0, 7000), -98);
	set_option64(other, UNIX64_SO_REUSE_ADDRESS, 1);
	EXPECT64(inet_call64(UNIX64_SYS_BIND, other, 0, 7000), 0);
	close64(other);
	pid = fork64();
	if (pid == 0) {
		EXPECT64(call64(UNIX64_SYS_SET_IDS, UNIX64_IDS_USER, 1000, 1000, 1000), 0);
		EXPECT64(inet_call64(UNIX64_SYS_BIND, inet_socket64(UNIX64_SOCK_STREAM), 0, 80), -13);
		EXPECT64(inet_call64(UNIX64_SYS_BIND, inet_socket64(UNIX64_SOCK_STREAM), 0, 8080), 0);
		stop64(0);
	}
	reap64(pid, 0);

	/* One read of more than a window holds. */
	inet_pair64(fds);
	pid = fork64();
	if (pid == 0) { produce64(fds[1], 65000, 8192); stop64(0); }
	EXPECT64(receive64(fds[0], large64, 65000, UNIX64_MSG_WAITALL), 65000);
	EXPECT64(large64[64999], stream64(64999));
	reap64(pid, 0);
	close64(fds[0]);
	close64(fds[1]);

	/* What was accepted no longer counts for the queue. */
	int32_t held[4][2];

	server = serve64(7001, 2);
	for (int i = 0; i < 4; i++) {
		held[i][0] = inet_socket64(UNIX64_SOCK_STREAM);
		set_option64(held[i][0], UNIX64_SO_SEND_TIMEOUT, 1000);
		EXPECT64(inet_call64(UNIX64_SYS_CONNECT, held[i][0], LOOPBACK64, 7001), 0);
		held[i][1] = (int32_t) accept64(server, NULL, 0);
	}
	for (int i = 0; i < 4; i++) { close64(held[i][0]); close64(held[i][1]); }
	close64(server);

	/* Both directions at once, each more than a window. */
	inet_pair64(fds);
	pid = fork64();
	if (pid == 0) {
		close64(fds[0]);
		int64_t reader = fork64();

		if (reader == 0) { consume64(fds[1], STREAM64, 3000); stop64(0); }
		produce64(fds[1], STREAM64, 5000);
		EXPECT64(shutdown64(fds[1], UNIX64_SHUT_WRITE), 0);
		reap64(reader, 0);
		stop64(0);
	}
	close64(fds[1]);
	int64_t writer = fork64();

	if (writer == 0) {
		produce64(fds[0], STREAM64, 8192);
		EXPECT64(shutdown64(fds[0], UNIX64_SHUT_WRITE), 0);
		stop64(0);
	}
	consume64(fds[0], STREAM64, 8192);
	reap64(writer, 0);
	reap64(pid, 0);
	close64(fds[0]);
}

static void datagrams64(void)
{
	struct UNIX_MESSAGE64 message;
	int a = inet_socket64(UNIX64_SOCK_DATAGRAM), b = inet_socket64(UNIX64_SOCK_DATAGRAM);
	uint16_t port;

	EXPECT64(inet_call64(UNIX64_SYS_BIND, a, LOOPBACK64, 7100), 0);
	EXPECT64(inet_call64(UNIX64_SYS_BIND, b, 0, 7100), -98);
	EXPECT64(call64(UNIX64_SYS_LISTEN, (uintptr_t) a, 1, 0, 0), -95);
	EXPECT64(poll64(a, UNIX64_POLLIN | UNIX64_POLLOUT, 0), UNIX64_POLLOUT);
	EXPECT64(send64(b, "x", 1, 0), -89);
	EXPECT64(send_to64(b, "one", 3, LOOPBACK64, 7100), 3);
	port = swap64(get_name64(b, 0).port);
	EXPECT64(port != 0, 1);
	EXPECT64(send_to64(b, "", 0, LOOPBACK64, 7100), 0);
	EXPECT64(send_to64(b, "three", 5, LOOPBACK64, 7100), 5);
	/* Each arrives whole, with its sender, or cut with a mark. */
	message = (struct UNIX_MESSAGE64) {.buffer = (uintptr_t) data64, .size = sizeof(data64)};
	EXPECT64(call64(UNIX64_SYS_RECEIVE, (uintptr_t) a, (uintptr_t) &message, 0, 0), 3);
	EXPECT64(swap64(message.address.port), port);
	EXPECT64(message.address.address, LOOPBACK64);
	EXPECT64(message.flags, 0);
	EXPECT64(receive64(a, data64, 10, 0), 0);
	message.size = 2;
	EXPECT64(call64(UNIX64_SYS_RECEIVE, (uintptr_t) a, (uintptr_t) &message,
		UNIX64_MSG_PEEK, 0), 2);
	EXPECT64(message.flags, UNIX64_MSG_TRUNCATED);
	EXPECT64(receive64(a, data64, 2, 0), 2);
	EXPECT64(receive64(a, data64, 2, UNIX64_MSG_DONTWAIT), -11);
	set_option64(a, UNIX64_SO_RECEIVE_TIMEOUT, 50);
	EXPECT64(receive64(a, data64, 2, 0), -11);

	/* A connected one hears only its peer. */
	EXPECT64(inet_call64(UNIX64_SYS_CONNECT, a, LOOPBACK64, port), 0);
	EXPECT64(swap64(get_name64(a, 1).port), port);
	EXPECT64(io64(UNIX64_SYS_WRITE, a, "to b", 4), 4);
	EXPECT64(io64(UNIX64_SYS_READ, b, data64, 100), 4);
	int c = inet_socket64(UNIX64_SOCK_DATAGRAM);

	EXPECT64(send_to64(c, "stranger", 8, LOOPBACK64, 7100), 8);
	EXPECT64(send_to64(b, "peer", 4, LOOPBACK64, 7100), 4);
	EXPECT64(receive64(a, data64, 100, 0), 4);
	struct UNIX_ADDRESS64 nobody = {0};

	EXPECT64(name64(UNIX64_SYS_CONNECT, a, &nobody), 0);
	EXPECT64(send_to64(c, "stranger", 8, LOOPBACK64, 7100), 8);
	EXPECT64(receive64(a, data64, 100, 0), 8);

	/* The largest one, one too large, and more than the queue holds. */
	for (size_t i = 0; i < sizeof(large64); i++) { large64[i] = stream64((uint32_t) i); }
	EXPECT64(send_to64(b, large64, sizeof(large64), LOOPBACK64, 7100), -90);
	EXPECT64(send_to64(b, large64, 65507, LOOPBACK64, 7100), 65507);
	for (int i = 0; i < 10; i++) { EXPECT64(send_to64(b, "dropped", 7, LOOPBACK64, 7100), 7); }
	for (size_t i = 0; i < sizeof(large64); i++) { large64[i] = 0; }
	EXPECT64(receive64(a, large64, sizeof(large64), 0), 65507);
	for (uint32_t i = 0; i < 65507; i++) {
		if (large64[i] != stream64(i)) { EXPECT64(i, -1); }
	}
	/* The largest leaves room for one of these. */
	EXPECT64(receive64(a, data64, 100, UNIX64_MSG_DONTWAIT), 7);
	EXPECT64(receive64(a, data64, 100, UNIX64_MSG_DONTWAIT), -11);
	EXPECT64(send_to64(b, "x", 1, 0xffffffffU, 7100), -13);
	EXPECT64(shutdown64(a, UNIX64_SHUT_READ), -107);
	close64(a);
	close64(b);
	close64(c);
}

/* With tools/socket_regression64.py on the host: the first byte says what it does. */
static int host64(uint16_t port, char request)
{
	int fd = inet_socket64(UNIX64_SOCK_STREAM);
	int64_t status;

	/* Without a route until DHCP has an answer. */
	for (int i = 0; i < 200; i++) {
		status = inet_call64(UNIX64_SYS_CONNECT, fd, HOST64, port);
		if (status != -101) { break; }
		sleep64(100);
	}
	EXPECT64(status, 0);
	EXPECT64(send64(fd, &request, 1, 0), 1);
	return fd;
}

static void outside64(uint16_t port)
{
	uint64_t start;
	uint32_t sent = 0;
	int64_t count, pid;
	int fd;

	/* It returns what it gets, while more goes out, until the end. */
	fd = host64(port, 'e');
	pid = fork64();
	if (pid == 0) {
		produce64(fd, STREAM64, 8192);
		EXPECT64(shutdown64(fd, UNIX64_SHUT_WRITE), 0);
		stop64(0);
	}
	consume64(fd, STREAM64, 8192);
	reap64(pid, 0);
	close64(fd);

	/* Nobody listens at port 1; nobody answers for the other address. */
	fd = inet_socket64(UNIX64_SOCK_STREAM);
	EXPECT64(inet_call64(UNIX64_SYS_CONNECT, fd, HOST64, 1), -111);
	EXPECT64(inet_call64(UNIX64_SYS_CONNECT, fd, HOST64, port), 0);
	close64(fd);
	fd = inet_socket64(UNIX64_SOCK_STREAM);
	set_option64(fd, UNIX64_SO_SEND_TIMEOUT, 300);
	start = now64();
	EXPECT64(inet_call64(UNIX64_SYS_CONNECT, fd, NOBODY64, port), -115);
	EXPECT64(now64() - start >= 300 && now64() - start < 2000, 1);
	EXPECT64(poll64(fd, UNIX64_POLLIN | UNIX64_POLLOUT, 0), 0);
	close64(fd);

	/* Without waiting. */
	fd = inet_socket64(UNIX64_SOCK_STREAM | UNIX64_SOCK_NONBLOCK);
	EXPECT64(inet_call64(UNIX64_SYS_CONNECT, fd, HOST64, port), -115);
	EXPECT64(inet_call64(UNIX64_SYS_CONNECT, fd, HOST64, port), -114);
	EXPECT64(send64(fd, "x", 1, 0), -11);
	EXPECT64(poll64(fd, UNIX64_POLLOUT, 5000), UNIX64_POLLOUT);
	EXPECT64(get_option64(fd, UNIX64_SO_ERROR), 0);
	EXPECT64(inet_call64(UNIX64_SYS_CONNECT, fd, HOST64, port), 0);
	EXPECT64(inet_call64(UNIX64_SYS_CONNECT, fd, HOST64, port), -106);

	/* It reads nothing for a second: writes stop short, then go on. */
	EXPECT64(send64(fd, "s", 1, 0), 1);
	start = now64();
	for (int stalls = 0; stalls < 1;) {
		for (size_t i = 0; i < sizeof(data64); i++) { data64[i] = stream64(sent + (uint32_t) i); }
		count = send64(fd, data64, sizeof(data64), 0);
		EXPECT64(count > 0 || count == -11, 1);
		if (count > 0) { sent += (uint32_t) count; }
		if (count == -11) { stalls += poll64(fd, UNIX64_POLLOUT, 300) == 0; }
	}
	EXPECT64(poll64(fd, UNIX64_POLLOUT, 5000), UNIX64_POLLOUT);
	EXPECT64(now64() - start >= 300, 1);
	EXPECT64(shutdown64(fd, UNIX64_SHUT_WRITE), 0);
	EXPECT64(poll64(fd, UNIX64_POLLIN, 10000) & UNIX64_POLLIN, UNIX64_POLLIN);
	uint32_t seen = 0;

	EXPECT64(receive64(fd, &seen, 4, UNIX64_MSG_WAITALL), 4);
	EXPECT64(seen, sent);
	EXPECT64(call64(UNIX64_SYS_FCNTL, (uintptr_t) fd, UNIX64_F_SETFL, 0, 0), 0);
	EXPECT64(receive64(fd, data64, 1, 0), 0);
	close64(fd);

	/* It says nothing for half a second, then a byte at a time. */
	fd = host64(port, 'd');
	set_option64(fd, UNIX64_SO_RECEIVE_TIMEOUT, 200);
	EXPECT64(receive64(fd, data64, 10, 0), -11);
	set_option64(fd, UNIX64_SO_RECEIVE_TIMEOUT, 0);
	EXPECT64(receive64(fd, data64, 10, UNIX64_MSG_WAITALL), 10);
	EXPECT64(data64[9], '9');
	EXPECT64(receive64(fd, data64, 1, 0), 0);
	close64(fd);

	/* It resets the connection. */
	fd = host64(port, 'r');
	EXPECT64(receive64(fd, data64, 1, 0), -104);
	EXPECT64(receive64(fd, data64, 1, 0), 0);
	EXPECT64(send64(fd, "x", 1, UNIX64_MSG_NOSIGNAL), -32);
	close64(fd);

	/* Datagrams, up to several fragments. */
	static const uint16_t sizes[] = {1, 1472, 1473, 8000};

	fd = inet_socket64(UNIX64_SOCK_DATAGRAM);
	EXPECT64(inet_call64(UNIX64_SYS_CONNECT, fd, HOST64, port), 0);
	EXPECT64(get_name64(fd, 0).address, ADDRESS64(10, 0, 2, 15));
	set_option64(fd, UNIX64_SO_RECEIVE_TIMEOUT, 3000);
	for (int i = 0; i < 4; i++) {
		for (uint32_t j = 0; j < sizes[i]; j++) { data64[j] = stream64(j + (uint32_t) i); }
		EXPECT64(send64(fd, data64, sizes[i], 0), sizes[i]);
		for (uint32_t j = 0; j < sizes[i]; j++) { data64[j] = 0; }
		EXPECT64(receive64(fd, data64, sizeof(data64), 0), sizes[i]);
		for (uint32_t j = 0; j < sizes[i]; j++) {
			if (data64[j] != stream64(j + (uint32_t) i)) { EXPECT64(j, -1); }
		}
	}
	close64(fd);
}

/* The host connects here: `count` echoes, more at once than may wait. */
static void inside64(int count)
{
	int server = serve64(7, 4);

	message64("socket: LISTEN\n");
	/* Let some of them wait for room in the queue. */
	sleep64(300);
	for (int i = 0; i < count; i++) {
		struct UNIX_ADDRESS64 peer;
		int fd = (int) accept64(server, &peer, 0);
		int64_t size, pid;

		EXPECT64(fd >= 3, 1);
		EXPECT64(peer.address, HOST64);
		pid = fork64();
		if (pid == 0) {
			close64(server);
			while ((size = receive64(fd, data64, sizeof(data64), 0)) > 0) {
				EXPECT64(send64(fd, data64, (size_t) size, 0), size);
			}
			EXPECT64(size, 0);
			stop64(0);
		}
		EXPECT64(pid > 0, 1);
		close64(fd);
		while (call64(UNIX64_SYS_WAITPID, (uintptr_t) -1, 0,
			UNIX64_WAIT_NOHANG, 0) > 0) { }
	}
	while (call64(UNIX64_SYS_WAITPID, (uintptr_t) -1, 0, 0, 0) > 0) { }
	close64(server);
}

static uint16_t number64(const char *text)
{
	uint16_t value = 0;

	while (*text != '\0' && (*text < '0' || *text > '9')) { text++; }
	while (*text >= '0' && *text <= '9') { value = (uint16_t) (value * 10 + *text++ - '0'); }
	return value;
}

static void connector64(uintptr_t index)
{
	results64[index] = inet_call64(UNIX64_SYS_CONNECT, shared64[0], LOOPBACK64,
		(uint16_t) shared64[1]);
	leave64(index);
}

static void lost_connector64(uintptr_t index)
{
	results64[index] = inet_call64(UNIX64_SYS_CONNECT, shared64[0], NOBODY64, 9);
	leave64(index);
}

static void bulk_sender64(uintptr_t index)
{
	results64[index] = send64(shared64[0], large64, 65000, UNIX64_MSG_NOSIGNAL);
	leave64(index);
}

static void poller64(uintptr_t index)
{
	results64[index] = poll64(shared64[0], UNIX64_POLLIN, 5000);
	leave64(index);
}

/* Until neither side takes more, even after a late acknowledgement. */
static uint32_t fill64(int fd, int patience)
{
	uint32_t total = 0, before;
	int64_t count;

again:
	before = total;
	do {
		for (size_t i = 0; i < sizeof(data64); i++) {
			data64[i] = stream64(total + (uint32_t) i);
		}
		count = send64(fd, data64, sizeof(data64), UNIX64_MSG_DONTWAIT);
		if (count > 0) { total += (uint32_t) count; }
	} while (count > 0);
	EXPECT64(count, -11);
	if (patience != 0 && before != total) {
		sleep64(patience);
		goto again;
	}
	return total;
}

/* What fill64() sent, while the stream goes on. */
static void drain64(int fd, uint32_t total)
{
	for (uint32_t at = 0; at < total;) {
		uint32_t part = total - at < sizeof(data64) ? total - at : sizeof(data64);
		int64_t count = receive64(fd, data64, part, 0);

		EXPECT64(count > 0, 1);
		for (int64_t i = 0; i < count; i++, at++) {
			if (data64[i] != stream64(at)) { EXPECT64(at, -1); }
		}
	}
}

enum { ACCEPT_WAIT64, RECEIVE_WAIT64, SEND_WAIT64, DATAGRAM_WAIT64, CONNECT_WAIT64, WAITS64 };

static int64_t wait64(int kind, int fd)
{
	switch (kind) {
	case ACCEPT_WAIT64: return accept64(fd, NULL, 0);
	case SEND_WAIT64: return send64(fd, "y", 1, 0);
	case CONNECT_WAIT64: return inet_call64(UNIX64_SYS_CONNECT, fd, NOBODY64, 9);
	default: return receive64(fd, data64, 1, 0);
	}
}

/* A signal ends each wait, or with SA_RESTART does not. */
static void inet_interrupts64(void)
{
	int64_t self = call64(UNIX64_SYS_GETPID, 0, 0, 0, 0);

	for (int step = 0; step < 2 * WAITS64; step++) {
		const int kind = step / 2, again = step % 2;
		int32_t fds[2] = {-1, -1};
		uint16_t port = 0;
		uint32_t total = 0;

		if (kind == RECEIVE_WAIT64 || kind == SEND_WAIT64) {
			inet_pair64(fds);
			if (kind == SEND_WAIT64) { total = fill64(fds[0], 300); }
		} else if (kind == ACCEPT_WAIT64) {
			fds[0] = serve64(0, 1);
		} else {
			fds[0] = inet_socket64(kind == CONNECT_WAIT64 ? UNIX64_SOCK_STREAM :
				UNIX64_SOCK_DATAGRAM);
			if (kind == DATAGRAM_WAIT64) {
				EXPECT64(inet_call64(UNIX64_SYS_BIND, fds[0], LOOPBACK64, 0), 0);
			} else {
				set_option64(fds[0], UNIX64_SO_SEND_TIMEOUT, 300);
			}
		}
		if (kind != CONNECT_WAIT64) { port = swap64(get_name64(fds[0], 0).port); }
		handled64 = 0;
		act64(UNIX64_SIGUSR1, (uintptr_t) handler64, again ? UNIX64_SA_RESTART : 0);
		int64_t pid = fork64();

		if (pid == 0) {
			sleep64(50);
			EXPECT64(call64(UNIX64_SYS_KILL, (uintptr_t) self, UNIX64_SIGUSR1, 0, 0), 0);
			if (!again) { stop64(0); }
			sleep64(50);
			switch (kind) {
			case ACCEPT_WAIT64:
				EXPECT64(inet_call64(UNIX64_SYS_CONNECT, inet_socket64(UNIX64_SOCK_STREAM),
					LOOPBACK64, port), 0);
				break;
			case RECEIVE_WAIT64: EXPECT64(send64(fds[1], "x", 1, 0), 1); break;
			case SEND_WAIT64: drain64(fds[1], total); break;
			case DATAGRAM_WAIT64:
				EXPECT64(send_to64(inet_socket64(UNIX64_SOCK_DATAGRAM), "x", 1, LOOPBACK64,
					port), 1);
				break;
			default: break;
			}
			stop64(0);
		}
		int64_t result = wait64(kind, fds[0]);

		EXPECT64(handled64, 1);
		if (!again) {
			EXPECT64(result, -4);
		} else if (kind == ACCEPT_WAIT64) {
			EXPECT64(result >= 3, 1);
			close64((int) result);
		} else {
			EXPECT64(result, kind == CONNECT_WAIT64 ? -115 : 1);
		}
		reap64(pid, 0);
		close64(fds[0]);
		if (fds[1] >= 0) { close64(fds[1]); }
	}
}

/* As races64(), and what only a network does. */
static void inet_races64(void)
{
	for (int round = 0; round < 10; round++) {
		int32_t fds[2];
		int64_t pid;
		uint16_t port;
		int fd;

		/* Closed under a reader. */
		inet_pair64(shared64);
		thread64(0, receiver64);
		sleep64(20);
		close64(shared64[0]);
		EXPECT64(send64(shared64[1], "a", 1, 0), 1);
		join64(0);
		EXPECT64(results64[0], 'a');
		EXPECT64(receive64(shared64[1], data64, 1, 0), 0);
		close64(shared64[1]);

		/* Shut down under a reader and a writer. */
		inet_pair64(shared64);
		thread64(0, receiver64);
		thread64(1, sender64);
		sleep64(20);
		EXPECT64(shutdown64(shared64[0], UNIX64_SHUT_BOTH), 0);
		join64(0);
		join64(1);
		EXPECT64(results64[0], 0);
		EXPECT64(results64[1], -32);
		close64(shared64[0]);
		close64(shared64[1]);

		/* Reset under both: one learns why, the other that it is over. */
		inet_pair64(shared64);
		thread64(0, receiver64);
		thread64(1, sender64);
		sleep64(20);
		close64(shared64[1]);
		join64(0);
		join64(1);
		EXPECT64((results64[0] == -104 && results64[1] == -32) ||
			(results64[0] == 0 && results64[1] == -104), 1);
		close64(shared64[0]);

		/* Reset after a part of a message: the next call learns why. */
		inet_pair64(shared64);
		(void) fill64(shared64[0], 0);
		thread64(0, bulk_sender64);
		drain64(shared64[1], 20000);
		sleep64(20);
		close64(shared64[1]);
		join64(0);
		EXPECT64(results64[0] > 0 && results64[0] < 65000, 1);
		EXPECT64(send64(shared64[0], "x", 1, UNIX64_MSG_NOSIGNAL), -104);
		EXPECT64(send64(shared64[0], "x", 1, UNIX64_MSG_NOSIGNAL), -32);
		close64(shared64[0]);

		/* A listener closed under two that accept listens until both have one. */
		server64 = serve64(0, 4);
		port = swap64(get_name64(server64, 0).port);
		thread64(0, acceptor64);
		thread64(1, acceptor64);
		sleep64(20);
		close64(server64);
		for (int i = 0; i < 2; i++) {
			fds[i] = inet_socket64(UNIX64_SOCK_STREAM);
			EXPECT64(inet_call64(UNIX64_SYS_CONNECT, fds[i], LOOPBACK64, port), 0);
		}
		join64(0);
		join64(1);
		EXPECT64(results64[0] >= 3 && results64[1] >= 3 && results64[0] != results64[1], 1);
		fd = inet_socket64(UNIX64_SOCK_STREAM);
		EXPECT64(inet_call64(UNIX64_SYS_CONNECT, fd, LOOPBACK64, port), -111);
		close64(fd);
		for (int i = 0; i < 2; i++) { close64((int) results64[i]); close64(fds[i]); }

		/* A datagram for a closed socket that somebody still reads. */
		shared64[0] = inet_socket64(UNIX64_SOCK_DATAGRAM);
		EXPECT64(inet_call64(UNIX64_SYS_BIND, shared64[0], LOOPBACK64, 7200), 0);
		thread64(0, receiver64);
		sleep64(20);
		close64(shared64[0]);
		fd = inet_socket64(UNIX64_SOCK_DATAGRAM);
		EXPECT64(inet_call64(UNIX64_SYS_BIND, fd, LOOPBACK64, 7200), -98);
		EXPECT64(send_to64(fd, "d", 1, LOOPBACK64, 7200), 1);
		join64(0);
		EXPECT64(results64[0], 'd');
		EXPECT64(inet_call64(UNIX64_SYS_BIND, fd, LOOPBACK64, 7200), 0);
		close64(fd);

		/* Two that connect one socket, one that polls it. */
		int server = serve64(0, 4);

		shared64[0] = inet_socket64(UNIX64_SOCK_STREAM);
		shared64[1] = swap64(get_name64(server, 0).port);
		thread64(0, connector64);
		thread64(1, connector64);
		join64(0);
		join64(1);
		EXPECT64(results64[0] + results64[1], -106);
		EXPECT64(results64[0] == 0 || results64[1] == 0, 1);
		thread64(2, poller64);
		fd = (int) accept64(server, NULL, 0);
		sleep64(20);
		close64(shared64[0]);
		join64(2);
		/* POLL looks at the descriptor, which is gone. */
		EXPECT64(results64[2], UNIX64_POLLNVAL);
		close64(fd);
		close64(server);

		/* Closed while it connects to nobody. */
		shared64[0] = inet_socket64(UNIX64_SOCK_STREAM);
		set_option64(shared64[0], UNIX64_SO_SEND_TIMEOUT, 50);
		thread64(0, lost_connector64);
		sleep64(20);
		close64(shared64[0]);
		join64(0);
		EXPECT64(results64[0], -115);

		/* A process ends while its threads wait: nothing stays behind. */
		pid = fork64();
		if (pid == 0) {
			server64 = serve64(7201, 1);
			shared64[0] = inet_socket64(UNIX64_SOCK_STREAM);
			thread64(0, acceptor64);
			thread64(1, lost_connector64);
			sleep64(20);
			stop64(0);
		}
		reap64(pid, 0);
		close64(serve64(7201, 1));
	}
}

/* Children that take every socket, then nothing, together with their connections'
 * memory. Afterwards all of it is there again.
 */
static void flood64(void)
{
	int64_t children[3];

	for (int round = 0; round < 4; round++) {
		for (int i = 0; i < 3; i++) {
			children[i] = fork64();
			if (children[i] != 0) { continue; }
			int64_t status;
			int count = 0;

			/* Streams have a pcb once they are bound. */
			while ((status = raw_inet64(i == 0 ? UNIX64_SOCK_DATAGRAM :
				UNIX64_SOCK_STREAM)) >= 0) {
				count++;
				if (i == 0) { continue; }
				int64_t bound = inet_call64(UNIX64_SYS_BIND, (int) status, 0, 0);

				EXPECT64(bound == 0 || bound == -105, 1);
			}
			EXPECT64(status == -23 || status == -24 || status == -105, 1);
			EXPECT64(count > 0, 1);
			sleep64(50);
			stop64(0);
		}
		for (int i = 0; i < 3; i++) { reap64(children[i], 0); }
	}
	/* Both directions of all connections full at once, more than once. */
	for (int i = 0; i < 2; i++) {
		children[i] = fork64();
		if (children[i] != 0) { continue; }
		int32_t fds[14][2];
		uint32_t sizes[14][2];

		for (int j = 0; j < 14; j++) { inet_pair64(fds[j]); }
		for (int round = 0; round < 3; round++) {
			for (int j = 0; j < 28; j++) { sizes[j / 2][j % 2] = fill64(fds[j / 2][j % 2], 0); }
			sleep64(100);
			for (int j = 0; j < 28; j++) {
				drain64(fds[j / 2][1 - j % 2], sizes[j / 2][j % 2]);
			}
		}
		stop64(0);
	}
	for (int i = 0; i < 2; i++) { reap64(children[i], 0); }
}

/* Short connections one after the other, from several at once: neither ports nor
 * pcbs in TIME_WAIT run out.
 */
static void churn64(void)
{
	int64_t children[3], server_pid;
	int server = serve64(7300, 8);

	server_pid = fork64();
	if (server_pid == 0) {
		for (int i = 0; i < 300; i++) {
			int fd = (int) accept64(server, NULL, 0);

			EXPECT64(receive64(fd, data64, 4, UNIX64_MSG_WAITALL), 4);
			EXPECT64(send64(fd, data64, 4, 0), 4);
			close64(fd);
		}
		stop64(0);
	}
	for (int i = 0; i < 3; i++) {
		children[i] = fork64();
		if (children[i] != 0) { continue; }
		for (uint32_t j = 0; j < 100; j++) {
			uint32_t value = j << 8 | (uint32_t) i, back = 0;
			int fd = inet_socket64(UNIX64_SOCK_STREAM);

			EXPECT64(inet_call64(UNIX64_SYS_CONNECT, fd, LOOPBACK64, 7300), 0);
			EXPECT64(send64(fd, &value, 4, 0), 4);
			EXPECT64(receive64(fd, &back, 4, UNIX64_MSG_WAITALL), 4);
			EXPECT64(back, value);
			EXPECT64(receive64(fd, data64, 1, 0), 0);
			close64(fd);
		}
		stop64(0);
	}
	for (int i = 0; i < 3; i++) { reap64(children[i], 0); }
	reap64(server_pid, 0);
	close64(server);
}

/* Through a network that loses, repeats, delays and reorders frames. */
static void poor64(uint16_t port)
{
	for (int i = 0; i < 2; i++) {
		int fd = host64(port, 'e');
		int64_t pid = fork64();

		if (pid == 0) {
			produce64(fd, POOR_STREAM64, 8192);
			EXPECT64(shutdown64(fd, UNIX64_SHUT_WRITE), 0);
			stop64(0);
		}
		consume64(fd, POOR_STREAM64, 8192);
		EXPECT64(receive64(fd, data64, 1, 0), 0);
		reap64(pid, 0);
		close64(fd);
	}
}

/* Parent and child wait, one for a connection and one for data, for a window
 * that somebody closes.
 */
static void block64(void)
{
	int server = listener64(NAME64, 1);
	int32_t fds[2];
	int64_t pid;

	unlink64(NAME64);
	pair64(fds);
	pid = fork64();
	message64("socket: WAIT\n");
	if (pid == 0) { EXPECT64(receive64(fds[0], data64, 1, 0), 0); }
	EXPECT64(accept64(server, NULL, 0), 0);
}

void exec_probe_entry64(uintptr_t argument, char **legacy_argv)
{
	uint64_t *stack = (void *) argument;
	const char *mode = ((char **) (stack + 1))[1];

	(void) legacy_argv;
	EXPECT64(stack[0], 2);
	switch (mode[0]) {
	case 's': streams64(); break;
	case 'n': names64(); break;
	case 'i': interrupts64(); break;
	case 'e': ignore_broken64(); exhaust64(); break;
	case 'r': races64(); break;
	case 'b': block64(); break;
	case 'l': loopback64(); break;
	case 'd': datagrams64(); break;
	case 'o': outside64(number64(mode)); break;
	case 'w': inet_interrupts64(); inet_races64(); break;
	case 'f': flood64(); break;
	case 'c': churn64(); break;
	case 'p': poor64(number64(mode)); break;
	case 'a': inside64(number64(mode)); break;
	default: EXPECT64(mode[0], 0);
	}
	pass64(mode);
}
#endif
