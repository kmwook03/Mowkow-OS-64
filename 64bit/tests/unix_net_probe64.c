/* Sockets and names through the real mlibc. Run by unix_libc_regression64.py, whose
 * argument is "net" and the port of a peer on the host. The name server is a child on
 * 127.0.0.1, so no name leaves this machine.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void require(int condition, int line, long value)
{
	if (condition) { return; }
	fprintf(stderr, "libc: FAIL NET %d value %ld errno %d\n", line, value, errno);
	exit(1);
}
#define REQUIRE(condition) require(!!(condition), __LINE__, 0)
#define EQUAL(value, expected) do { \
	long equal_value = (long) (value); \
	require(equal_value == (long) (expected), __LINE__, equal_value); \
} while (0)
#define FAILS(call, code) do { \
	errno = 0; \
	EQUAL(call, -1); \
	EQUAL(errno, code); \
} while (0)

static long milliseconds(void)
{
	struct timespec now;

	clock_gettime(CLOCK_MONOTONIC, &now);
	return now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* --- the name server ------------------------------------------------------ */

struct reply {
	unsigned char data[600];
	size_t size;
};

static void put(struct reply *reply, const void *bytes, size_t size)
{
	memcpy(reply->data + reply->size, bytes, size);
	reply->size += size;
}

static void put16(struct reply *reply, unsigned int value)
{
	unsigned char bytes[2] = {(unsigned char) (value >> 8), (unsigned char) value};

	put(reply, bytes, 2);
}

/* One record of the question's name, or of `owner`. */
static void record(struct reply *reply, const char *owner, size_t owner_size, int type,
	unsigned int length, const void *data, size_t size)
{
	if (owner == NULL) { put16(reply, 0xc00c); } else { put(reply, owner, owner_size); }
	put16(reply, (unsigned int) type);
	put16(reply, 1);
	put16(reply, 0);
	put16(reply, 60);
	put16(reply, length);
	put(reply, data, size);
	reply->data[7]++;
}

static void question_name(const unsigned char *query, char *name)
{
	size_t at = 12, length = 0;

	while (query[at] != 0) {
		memcpy(name + length, query + at + 1, query[at]);
		length += query[at];
		at += query[at] + 1U;
		name[length++] = '.';
	}
	name[length - 1] = '\0';
}

#define ADDRESS "\x0a\x01\x02\x03"
#define GOOD "\4good\4test"

static void serve_names(int fd)
{
	int late = 0;

	for (;;) {
		unsigned char query[512];
		struct sockaddr_in from;
		socklen_t from_size = sizeof(from);
		ssize_t size = recvfrom(fd, query, sizeof(query), 0, (struct sockaddr *) &from,
			&from_size);
		struct reply reply = {.size = (size_t) size};
		char name[256];

		if (size < 17) { _exit(1); }
		memcpy(reply.data, query, reply.size);
		reply.data[2] = 0x81;
		reply.data[3] = 0x80;
		question_name(query, name);
#define SEND() ((void) sendto(fd, reply.data, reply.size, 0, (struct sockaddr *) &from, from_size))
		if (strcmp(name, "silent.test") == 0 || (strcmp(name, "late.test") == 0 && !late++)) {
			continue;
		} else if (strcmp(name, "none.test") == 0) {
			reply.data[3] |= 3;
		} else if (strcmp(name, "busy.test") == 0) {
			reply.data[3] |= 2;
		} else if (strcmp(name, "alias.test") == 0) {
			record(&reply, NULL, 0, 5, sizeof(GOOD), GOOD, sizeof(GOOD));
			record(&reply, GOOD, sizeof(GOOD), 1, 4, ADDRESS, 4);
		} else if (strcmp(name, "many.test") == 0) {
			for (int i = 0; i < 20; i++) {
				unsigned char address[4] = {10, 0, 0, (unsigned char) i};

				record(&reply, NULL, 0, 1, 4, address, 4);
			}
		} else if (strcmp(name, "3.2.1.10.in-addr.arpa") == 0) {
			record(&reply, NULL, 0, 12, sizeof(GOOD), GOOD, sizeof(GOOD));
		} else if (strcmp(name, "loop.test") == 0) {
			/* A name that points at itself, then a record it would hide. */
			unsigned char self[2] = {0xc0, (unsigned char) reply.size};

			record(&reply, (char *) self, 2, 1, 4, ADDRESS, 4);
		} else if (strcmp(name, "wrong.test") == 0) {
			/* Too long for an address, then more than the packet has. */
			unsigned char large[200] = {0};

			record(&reply, NULL, 0, 1, sizeof(large), large, sizeof(large));
			record(&reply, NULL, 0, 1, 0xffff, ADDRESS, 4);
		} else if (strcmp(name, "short.test") == 0) {
			record(&reply, NULL, 0, 1, 4, ADDRESS, 4);
			reply.size -= 9;
		} else if (strcmp(name, "liar.test") == 0) {
			/* Another number, another question, no answer at all; then the truth. */
			record(&reply, NULL, 0, 1, 4, "\6\6\6\6", 4);
			reply.data[0] ^= 1;
			SEND();
			reply.data[0] ^= 1;
			reply.data[13] ^= 3;
			SEND();
			reply.data[13] ^= 3;
			reply.data[2] = 1;
			SEND();
			reply.data[2] = 0x81;
			(void) sendto(fd, reply.data, 5, 0, (struct sockaddr *) &from, from_size);
			reply.size = (size_t) size;
			reply.data[7] = 0;
			record(&reply, NULL, 0, 1, 4, ADDRESS, 4);
		} else {
			record(&reply, NULL, 0, 1, 4, ADDRESS, 4);
		}
		SEND();
	}
}

static int lookup(const char *name, char *text)
{
	struct addrinfo hints = {.ai_family = AF_INET, .ai_socktype = SOCK_STREAM}, *list = NULL;
	int count = 0, status = getaddrinfo(name, "80", &hints, &list);

	if (status != 0) { return -status; }
	for (struct addrinfo *it = list; it != NULL; it = it->ai_next, count++) {
		struct sockaddr_in *inet = (struct sockaddr_in *) it->ai_addr;

		EQUAL(it->ai_family, AF_INET);
		EQUAL(it->ai_addrlen, sizeof(*inet));
		EQUAL(ntohs(inet->sin_port), 80);
		if (count == 0) { inet_ntop(AF_INET, &inet->sin_addr, text, INET_ADDRSTRLEN); }
	}
	freeaddrinfo(list);
	return count;
}

static void names(void)
{
	struct sockaddr_in inet = {.sin_family = AF_INET, .sin_port = htons(53)};
	struct addrinfo hints = {0}, *list;
	char text[64], service[16];
	unsigned char bytes[16];
	long start;

	/* Numbers, without a server. */
	EQUAL(inet_pton(AF_INET, "1.2.3.4", bytes), 1);
	EQUAL(memcmp(bytes, "\1\2\3\4", 4), 0);
	EQUAL(inet_pton(AF_INET, "1.2.3", bytes), 0);
	EQUAL(inet_pton(AF_INET, "1.2.3.4.5", bytes), 0);
	EQUAL(inet_pton(AF_INET, "", bytes), 0);
	EQUAL(inet_pton(AF_INET, "1..2.3", bytes), 0);
	EQUAL(inet_pton(AF_INET6, "cafe", bytes), 0);
	EQUAL(inet_pton(AF_INET6, "::1", bytes), 1);
	EQUAL(inet_pton(AF_INET6, "1:2:3:4:5:6:7:8", bytes), 1);
	EQUAL(lookup("10.0.2.2", text), 1);
	EQUAL(strcmp(text, "10.0.2.2"), 0);
	EQUAL(lookup(NULL, text), 1);
	EQUAL(strcmp(text, "127.0.0.1"), 0);
	hints = (struct addrinfo) {.ai_flags = AI_NUMERICHOST};
	EQUAL(getaddrinfo("cafe", "80", &hints, &list), EAI_NONAME);
	hints = (struct addrinfo) {.ai_family = AF_INET6, .ai_flags = AI_ADDRCONFIG};
	EQUAL(getaddrinfo("localhost", "80", &hints, &list), EAI_NONAME);
	/* Without a type both kinds come, linked. */
	hints = (struct addrinfo) {.ai_flags = AI_PASSIVE, .ai_family = AF_INET};
	EQUAL(getaddrinfo(NULL, "7", &hints, &list), 0);
	EQUAL(list->ai_socktype, SOCK_STREAM);
	EQUAL(list->ai_next->ai_socktype, SOCK_DGRAM);
	EQUAL(((struct sockaddr_in *) list->ai_next->ai_addr)->sin_port, htons(7));
	EQUAL(((struct sockaddr_in *) list->ai_next->ai_addr)->sin_addr.s_addr, INADDR_ANY);
	REQUIRE(list->ai_next->ai_next == NULL);
	freeaddrinfo(list);

	/* Files. */
	EQUAL(lookup("localhost", text), 1);
	EQUAL(strcmp(text, "127.0.0.1"), 0);
	EQUAL(lookup("SECOND", text), 1);
	EQUAL(strcmp(text, "10.9.8.7"), 0);
	hints = (struct addrinfo) {.ai_socktype = SOCK_STREAM, .ai_flags = AI_CANONNAME};
	EQUAL(getaddrinfo("second", "www", &hints, &list), 0);
	EQUAL(strcmp(list->ai_canonname, "first"), 0);
	EQUAL(((struct sockaddr_in *) list->ai_addr)->sin_port, htons(80));
	freeaddrinfo(list);
	EQUAL(getaddrinfo("second", "nothing", &hints, &list), EAI_SERVICE);
	EQUAL(getaddrinfo("second", "65536", &hints, &list), EAI_SERVICE);
	EQUAL(ntohs((uint16_t) getservbyname("domain", "udp")->s_port), 53);
	EQUAL(strcmp(getservbyport(htons(80), "tcp")->s_name, "http"), 0);
	REQUIRE(getservbyname("http", "udp") == NULL);
	inet_pton(AF_INET, "10.9.8.7", &inet.sin_addr);
	EQUAL(getnameinfo((struct sockaddr *) &inet, sizeof(inet), text, sizeof(text), service,
		sizeof(service), 0), 0);
	EQUAL(strcmp(text, "first"), 0);
	EQUAL(strcmp(service, "domain"), 0);
	EQUAL(getnameinfo((struct sockaddr *) &inet, sizeof(inet), text, sizeof(text), service,
		sizeof(service), NI_NUMERICHOST | NI_NUMERICSERV), 0);
	EQUAL(strcmp(text, "10.9.8.7"), 0);
	EQUAL(strcmp(service, "53"), 0);

	/* The server: a child, on the only address resolv.conf names. */
	int fd = socket(AF_INET, SOCK_DGRAM, 0);

	inet.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	EQUAL(bind(fd, (struct sockaddr *) &inet, sizeof(inet)), 0);
	pid_t server = fork();

	if (server == 0) { serve_names(fd); }
	REQUIRE(server > 0);
	close(fd);
	EQUAL(lookup("good.test", text), 1);
	EQUAL(strcmp(text, "10.1.2.3"), 0);
	EQUAL(lookup("good.test.", text), 1);
	EQUAL(lookup("alias.test", text), 1);
	EQUAL(strcmp(text, "10.1.2.3"), 0);
	EQUAL(getaddrinfo("alias.test", "80", &(struct addrinfo) {.ai_socktype = SOCK_STREAM,
		.ai_flags = AI_CANONNAME}, &list), 0);
	EQUAL(strcmp(list->ai_canonname, "good.test"), 0);
	freeaddrinfo(list);
	EQUAL(lookup("many.test", text), 20);
	EQUAL(lookup("none.test", text), -EAI_NONAME);
	EQUAL(lookup("busy.test", text), -EAI_AGAIN);
	EQUAL(lookup("loop.test", text), -EAI_NONAME);
	EQUAL(lookup("wrong.test", text), -EAI_NONAME);
	EQUAL(lookup("short.test", text), -EAI_NONAME);
	EQUAL(lookup("liar.test", text), 1);
	EQUAL(strcmp(text, "10.1.2.3"), 0);
	EQUAL(lookup("a..b", text), -EAI_NONAME);
	EQUAL(lookup("", text), -EAI_NONAME);
	EQUAL(lookup("x234567890123456789012345678901234567890123456789012345678901234.test",
		text), -EAI_NONAME);
	struct hostent *host = gethostbyname("good.test");

	REQUIRE(host != NULL && host->h_addrtype == AF_INET);
	EQUAL(memcmp(host->h_addr_list[0], ADDRESS, 4), 0);
	REQUIRE(gethostbyname("none.test") == NULL);
	inet_pton(AF_INET, "10.1.2.3", &inet.sin_addr);
	EQUAL(getnameinfo((struct sockaddr *) &inet, sizeof(inet), text, sizeof(text), NULL, 0,
		NI_NAMEREQD), 0);
	EQUAL(strcmp(text, "good.test"), 0);
	EQUAL(getnameinfo((struct sockaddr *) &inet, sizeof(inet), text, 5, NULL, 0, 0),
		EAI_OVERFLOW);
	/* One lost question, then a server that never answers. */
	start = milliseconds();
	EQUAL(lookup("late.test", text), 1);
	REQUIRE(milliseconds() - start >= 1900 && milliseconds() - start < 4000);
	start = milliseconds();
	EQUAL(lookup("silent.test", text), -EAI_AGAIN);
	REQUIRE(milliseconds() - start >= 5900 && milliseconds() - start < 9000);
	kill(server, SIGKILL);
	EQUAL(waitpid(server, NULL, 0), server);
	/* Every lookup closed its descriptor. */
	int next = dup(0);

	EQUAL(next, fd);
	close(next);
	printf("libc: NET names\n");
}

/* --- sockets -------------------------------------------------------------- */

static void locals(void)
{
	struct sockaddr_un address = {.sun_family = AF_UNIX, .sun_path = "/tmp/net.sock"}, peer;
	socklen_t size = sizeof(peer);
	struct timeval limit = {1, 500000}, back;
	int fds[2], value = 1;

	EQUAL(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds), 0);
	EQUAL(send(fds[0], "abcdef", 6, 0), 6);
	/* Scattered and gathered. */
	char one[2], two[8];
	struct iovec parts[2] = {{one, sizeof(one)}, {two, sizeof(two)}};
	struct msghdr message = {.msg_iov = parts, .msg_iovlen = 2};

	EQUAL(recvmsg(fds[1], &message, 0), 6);
	EQUAL(memcmp(one, "ab", 2) | memcmp(two, "cdef", 4), 0);
	EQUAL(message.msg_flags, 0);
	parts[1].iov_len = 3;
	EQUAL(sendmsg(fds[1], &message, 0), 5);
	EQUAL(recv(fds[0], two, sizeof(two), 0), 5);
	EQUAL(memcmp(two, "abcde", 5), 0);
	message.msg_controllen = 16;
	message.msg_control = two;
	FAILS(sendmsg(fds[1], &message, 0), EOPNOTSUPP);
	FAILS(recv(fds[0], two, 1, MSG_OOB), EOPNOTSUPP);
	FAILS(recv(fds[0], two, 1, MSG_DONTWAIT), EAGAIN);
	/* Errors of options arrive through errno. */
	FAILS(setsockopt(fds[0], SOL_SOCKET, SO_LINGER, &limit, sizeof(limit)), ENOPROTOOPT);
	FAILS(setsockopt(fds[0], IPPROTO_TCP, TCP_NODELAY, &value, sizeof(value)), ENOPROTOOPT);
	FAILS(getsockopt(0, SOL_SOCKET, SO_ERROR, &value, &size), ENOTSOCK);
	FAILS(setsockopt(99, SOL_SOCKET, SO_ERROR, &value, sizeof(value)), EBADF);
	EQUAL(setsockopt(fds[0], SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit)), 0);
	size = sizeof(back);
	EQUAL(getsockopt(fds[0], SOL_SOCKET, SO_RCVTIMEO, &back, &size), 0);
	REQUIRE(back.tv_sec == 1 && back.tv_usec == 500000 && size == sizeof(back));
	limit.tv_usec = 1000000;
	FAILS(setsockopt(fds[0], SOL_SOCKET, SO_RCVTIMEO, &limit, sizeof(limit)), EDOM);
	close(fds[0]);
	signal(SIGPIPE, SIG_IGN);
	FAILS(send(fds[1], "x", 1, 0), EPIPE);
	signal(SIGPIPE, SIG_DFL);
	close(fds[1]);

	int server = socket(AF_UNIX, SOCK_STREAM, 0), client = socket(AF_UNIX, SOCK_STREAM, 0);

	EQUAL(bind(server, (struct sockaddr *) &address, sizeof(address)), 0);
	EQUAL(listen(server, SOMAXCONN), 0);
	EQUAL(connect(client, (struct sockaddr *) &address, sizeof(address)), 0);
	size = sizeof(peer);
	int accepted = accept4(server, (struct sockaddr *) &peer, &size, SOCK_NONBLOCK);

	REQUIRE(accepted >= 0);
	EQUAL(size, offsetof(struct sockaddr_un, sun_path));
	size = sizeof(peer);
	EQUAL(getpeername(client, (struct sockaddr *) &peer, &size), 0);
	EQUAL(strcmp(peer.sun_path, "/tmp/net.sock"), 0);
	EQUAL(size, offsetof(struct sockaddr_un, sun_path) + sizeof("/tmp/net.sock"));
	FAILS(recv(accepted, one, 1, 0), EAGAIN);
	close(accepted);
	close(client);
	close(server);
	unlink("/tmp/net.sock");
	/* Names that are no files, and other families. */
	client = socket(AF_UNIX, SOCK_STREAM, 0);
	address.sun_path[0] = '\0';
	FAILS(bind(client, (struct sockaddr *) &address, sizeof(address)), EINVAL);
	memset(address.sun_path, 'x', sizeof(address.sun_path));
	FAILS(bind(client, (struct sockaddr *) &address, sizeof(address)), ENAMETOOLONG);
	close(client);
	FAILS(socket(AF_INET6, SOCK_STREAM, 0), EAFNOSUPPORT);
	FAILS(socket(AF_INET, SOCK_RAW, 1), ESOCKTNOSUPPORT);
	printf("libc: NET local\n");
}

static int host_socket(const char *port, char request)
{
	struct addrinfo hints = {.ai_socktype = SOCK_STREAM}, *list;

	EQUAL(getaddrinfo("10.0.2.2", port, &hints, &list), 0);
	int fd = socket(list->ai_family, list->ai_socktype, list->ai_protocol);

	EQUAL(connect(fd, list->ai_addr, list->ai_addrlen), 0);
	freeaddrinfo(list);
	EQUAL(write(fd, &request, 1), 1);
	return fd;
}

static void host(const char *port)
{
	struct sockaddr_in address;
	socklen_t size = sizeof(address);
	char line[64];
	int fd = host_socket(port, 'e'), value = 0;

	/* A stream is a FILE like any other. */
	FILE *out = fdopen(dup(fd), "w"), *in = fdopen(fd, "r");

	for (int i = 0; i < 2000; i++) { fprintf(out, "line %d\n", i); }
	EQUAL(fclose(out), 0);
	EQUAL(shutdown(fd, SHUT_WR), 0);
	for (int i = 0; i < 2000; i++) {
		char expected[64];

		snprintf(expected, sizeof(expected), "line %d\n", i);
		REQUIRE(fgets(line, sizeof(line), in) != NULL);
		EQUAL(strcmp(line, expected), 0);
	}
	REQUIRE(fgets(line, sizeof(line), in) == NULL && feof(in));
	fclose(in);

	/* select() sees a connection come up, then data. */
	fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
	address = (struct sockaddr_in) {.sin_family = AF_INET, .sin_port = htons((uint16_t) atoi(port))};
	inet_pton(AF_INET, "10.0.2.2", &address.sin_addr);
	FAILS(connect(fd, (struct sockaddr *) &address, sizeof(address)), EINPROGRESS);
	fd_set set;
	struct timeval limit = {5, 0};

	FD_ZERO(&set);
	FD_SET(fd, &set);
	EQUAL(select(fd + 1, NULL, &set, NULL, &limit), 1);
	size = sizeof(value);
	EQUAL(getsockopt(fd, SOL_SOCKET, SO_ERROR, &value, &size), 0);
	EQUAL(value, 0);
	value = 1;
	EQUAL(setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &value, sizeof(value)), 0);
	EQUAL(send(fd, "eok", 3, 0), 3);
	EQUAL(select(fd + 1, &set, NULL, NULL, &limit), 1);
	size = sizeof(address);
	EQUAL(getpeername(fd, (struct sockaddr *) &address, &size), 0);
	EQUAL(ntohs(address.sin_port), atoi(port));
	EQUAL(size, sizeof(address));
	/* No reading what it refused: the peer closed port 1. */
	close(fd);
	fd = socket(AF_INET, SOCK_STREAM, 0);
	address.sin_port = htons(1);
	FAILS(connect(fd, (struct sockaddr *) &address, sizeof(address)), ECONNREFUSED);
	close(fd);

	/* A datagram in pieces, cut on the way in. */
	fd = socket(AF_INET, SOCK_DGRAM, 0);
	address.sin_port = htons((uint16_t) atoi(port));
	struct iovec parts[2] = {{"data", 4}, {"gram", 4}};
	struct msghdr message = {
		.msg_name = &address, .msg_namelen = sizeof(address), .msg_iov = parts, .msg_iovlen = 2
	};

	EQUAL(sendmsg(fd, &message, 0), 8);
	memset(&address, 0, sizeof(address));
	parts[0] = (struct iovec) {line, 6};
	message.msg_iovlen = 1;
	EQUAL(recvmsg(fd, &message, 0), 6);
	EQUAL(memcmp(line, "datagr", 6), 0);
	EQUAL(message.msg_flags, MSG_TRUNC);
	EQUAL(message.msg_namelen, sizeof(address));
	EQUAL(ntohs(address.sin_port), atoi(port));
	close(fd);
	printf("libc: NET host\n");
}

/* --- threads -------------------------------------------------------------- */

static void *accepting(void *fd)
{
	(void) accept(*(int *) fd, NULL, NULL);
	return NULL;
}

static void *receiving(void *fd)
{
	char byte;

	(void) recv(*(int *) fd, &byte, 1, 0);
	return NULL;
}

/* Cancelled where it waits, and the descriptor still works. */
static void cancellation(void)
{
	struct sockaddr_in address = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	socklen_t size = sizeof(address);
	int server = socket(AF_INET, SOCK_STREAM, 0), client = socket(AF_INET, SOCK_STREAM, 0);
	pthread_t thread;
	void *result;

	EQUAL(bind(server, (struct sockaddr *) &address, sizeof(address)), 0);
	EQUAL(getsockname(server, (struct sockaddr *) &address, &size), 0);
	EQUAL(listen(server, 1), 0);
	EQUAL(pthread_create(&thread, NULL, accepting, &server), 0);
	usleep(50000);
	EQUAL(pthread_cancel(thread), 0);
	EQUAL(pthread_join(thread, &result), 0);
	REQUIRE(result == PTHREAD_CANCELED);
	EQUAL(connect(client, (struct sockaddr *) &address, sizeof(address)), 0);
	int accepted = accept(server, NULL, NULL);

	REQUIRE(accepted >= 0);
	EQUAL(pthread_create(&thread, NULL, receiving, &accepted), 0);
	usleep(50000);
	EQUAL(pthread_cancel(thread), 0);
	EQUAL(pthread_join(thread, &result), 0);
	REQUIRE(result == PTHREAD_CANCELED);
	char byte;

	EQUAL(send(client, "x", 1, 0), 1);
	EQUAL(recv(accepted, &byte, 1, 0), 1);
	close(client);
	close(accepted);
	close(server);
	printf("libc: NET cancellation\n");
}

int main(int argc, char **argv)
{
	REQUIRE(argc >= 2 && strncmp(argv[1], "net", 3) == 0);
	setvbuf(stdout, NULL, _IOLBF, 0);
	locals();
	host(argv[1] + 3);
	cancellation();
	names();
	printf("libc: NET PASS\n");
	return 0;
}
