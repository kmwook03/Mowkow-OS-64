/* Sockets: endpoints that descriptors share, and the system calls on them.
 *
 * Local streams are a pair of pipes. A connection is complete once CONNECT
 * returns, whether or not anybody has accepted it. socket_inet64.c has the rest.
 */
#include <arch/platform64.h>
#include <fd64.h>
#include <kstring64.h>
#include <net64.h>
#include <socket64.h>
#include <unix_wait64.h>
#include <user_access64.h>
#include <vfs64.h>

/* Clear of every filesystem's and pipe's identities. */
#define SOCKET_IDENTITY64 ((1ULL << 60) | (1ULL << 59))

static struct SOCKET64 sockets64[SOCKET64_MAX];

int socket64_allocate(uint16_t domain, uint16_t type, struct SOCKET64 **result)
{
	for (size_t i = 0; i < SOCKET64_MAX; i++) {
		struct SOCKET64 *socket = &sockets64[i];

		if (socket->used) { continue; }
		*socket = (struct SOCKET64) {
			.used = 1, .domain = domain, .type = type,
			.name.family = domain, .peer.family = domain,
		};
		*result = socket;
		return 0;
	}
	return -23;
}

void socket64_free(struct SOCKET64 *socket)
{
	struct SOCKET64 *pending = socket->pending;

	if (socket->domain == UNIX64_AF_INET) { inet64_free(socket); }
	if (socket->in != NULL) { pipe64_close(socket->in, PIPE64_READER); }
	if (socket->out != NULL) { pipe64_close(socket->out, PIPE64_WRITER); }
	if (socket->node != NULL) { vfs_node_put64(socket->node); }
	socket->used = socket->listening = 0;
	/* Whoever waits for room in the queue finds no listener now. */
	process64_wake_on64(socket);
	while (pending != NULL) {
		struct SOCKET64 *next = pending->next;

		socket64_free(pending);
		pending = next;
	}
}

void socket64_queue(struct SOCKET64 *listener, struct SOCKET64 *incoming)
{
	struct SOCKET64 **last = &listener->pending;

	while (*last != NULL) { last = &(*last)->next; }
	*last = incoming;
	listener->waiting++;
	process64_wake_on64(listener);
}

/* Caller holds irq-save. */
static int link64(struct SOCKET64 *a, struct SOCKET64 *b)
{
	int status = pipe64_open(&a->in);

	if (status != 0) { return status; }
	status = pipe64_open(&a->out);
	if (status != 0) {
		pipe64_close(a->in, PIPE64_READER);
		pipe64_close(a->in, PIPE64_WRITER);
		a->in = NULL;
		return status;
	}
	b->in = a->out;
	b->out = a->in;
	a->connected = b->connected = 1;
	return 0;
}

/* SOCKET, or SOCKETPAIR with `output`. */
static int64_t create64(struct PROCESS64 *process, uint64_t domain, uint64_t type,
	uint64_t protocol, void *output)
{
	unsigned int flags = type & UNIX64_SOCK_NONBLOCK ? PROCESS_FILE_NONBLOCK64 : 0;
	int cloexec = !!(type & UNIX64_SOCK_CLOEXEC), count = output != NULL ? 2 : 1;
	struct SOCKET64 *made[2] = {NULL, NULL};
	struct USER_ACCESS64 access = {0};
	int32_t fds[2] = {-1, -1};
	int status = 0;
	uint64_t irq;

	type &= ~(uint64_t) (UNIX64_SOCK_NONBLOCK | UNIX64_SOCK_CLOEXEC);
	if (domain != UNIX64_AF_LOCAL && domain != UNIX64_AF_INET) { return -97; }
	if (type != UNIX64_SOCK_STREAM &&
		(type != UNIX64_SOCK_DATAGRAM || domain != UNIX64_AF_INET)) { return -94; }
	/* TCP and UDP may be named. */
	if (protocol != 0 && (domain != UNIX64_AF_INET ||
		protocol != (type == UNIX64_SOCK_STREAM ? 6 : 17))) { return -93; }
	if (output != NULL) {
		status = user_access_begin64(&access, output, sizeof(fds), USER_WRITE64);
		if (status != 0) { return status; }
	}
	irq = platform_irq_save64();
	for (int i = 0; i < count && status == 0; i++) {
		status = socket64_allocate((uint16_t) domain, (uint16_t) type, &made[i]);
	}
	if (status == 0 && output != NULL) { status = link64(made[0], made[1]); }
	if (status == 0 && domain == UNIX64_AF_INET) { status = inet64_create(made[0]); }
	for (int i = 0; i < count && status == 0; i++) {
		status = process_file_socket64(process, made[i], flags, cloexec, &fds[i]);
	}
	if (status != 0) {
		/* A descriptor owns its socket. */
		if (fds[0] >= 0) { process_file_close64(&process->files[fds[0]]); made[0] = NULL; }
		for (int i = 0; i < 2; i++) {
			if (made[i] != NULL) { socket64_free(made[i]); }
		}
	}
	platform_irq_restore64(irq);
	if (status == 0 && output != NULL) {
		status = copy_to_user_access64(&access, fds, sizeof(fds));
	}
	user_access_end64(&access);
	return status != 0 ? status : output != NULL ? 0 : fds[0];
}

static int64_t bind64(struct PROCESS64 *process, struct SOCKET64 *socket,
	const struct UNIX_ADDRESS64 *address)
{
	struct UNIX_FILE64 file;
	uint64_t irq;
	int status;

	if (socket->domain == UNIX64_AF_INET) {
		irq = platform_irq_save64();
		status = inet64_bind(socket, address);
		platform_irq_restore64(irq);
		return status;
	}
	if (socket->node != NULL || socket->connected) { return -22; }
	status = process_file_open_private64(process, &file, address->path, FILE_WRITING64 |
		FD64_OPEN_SOCKET64 | FILE_CREATE64 | FD64_OPEN_EXCL |
		FD64_OPEN_MODE64(0777 & ~process->umask));
	/* Other filesystems do not know the flag. */
	if (status != 0) { return status == -17 ? -98 : status == -22 ? -95 : status; }
	irq = platform_irq_save64();
	if (socket->node == NULL) {
		socket->node = file.node;
		socket->name = *address;
		file.node = NULL;
	} else {
		status = -22;
	}
	platform_irq_restore64(irq);
	process_file_close_private64(&file);
	return status;
}

static int64_t listen64(struct SOCKET64 *socket, int64_t backlog)
{
	uint64_t irq = platform_irq_save64();
	unsigned int old = socket->backlog;
	int status = 0;

	if (socket->domain != UNIX64_AF_INET && (socket->connected || socket->node == NULL)) {
		status = -22;
	}
	if (status == 0) {
		socket->backlog = backlog < 1 ? 1 : backlog > SOCKET64_BACKLOG ? SOCKET64_BACKLOG :
			(unsigned int) backlog;
		if (socket->domain == UNIX64_AF_INET) { status = inet64_listen(socket); }
	}
	if (status == 0) {
		socket->listening = 1;
		process64_wake_on64(socket);
	} else {
		socket->backlog = old;
	}
	platform_irq_restore64(irq);
	return status;
}

static int64_t accept64(struct PROCESS64 *process, struct UNIX_FILE64 *file, void *output,
	uint64_t flags)
{
	struct SOCKET64 *socket = file->socket;
	const uint64_t start = unix_ticks64();
	struct USER_ACCESS64 access = {0};
	struct UNIX_ADDRESS64 peer;
	int status = 0, fd = -1;

	if (flags & ~(uint64_t) (UNIX64_SOCK_CLOEXEC | UNIX64_SOCK_NONBLOCK)) { return -22; }
	if (output != NULL) {
		status = user_access_begin64(&access, output, sizeof(peer), USER_WRITE64);
	}
	while (status == 0 && fd < 0) {
		uint64_t irq = platform_irq_save64();
		struct SOCKET64 *incoming = socket->pending;

		if (!socket->listening) {
			status = -22;
		} else if (incoming != NULL) {
			/* Without a descriptor for it, it stays in the queue. */
			status = process_file_socket64(process, incoming,
				flags & UNIX64_SOCK_NONBLOCK ? PROCESS_FILE_NONBLOCK64 : 0,
				!!(flags & UNIX64_SOCK_CLOEXEC), &fd);
			if (status == 0) {
				peer = incoming->peer;
				socket->pending = incoming->next;
				socket->waiting--;
				if (incoming->domain == UNIX64_AF_INET) { inet64_accepted(incoming); }
				process64_wake_on64(socket);
			}
		} else {
			status = file->flags & PROCESS_FILE_NONBLOCK64 ? -11 :
				pipe64_wait(socket, start, socket->receive_ticks);
		}
		platform_irq_restore64(irq);
	}
	if (status == 0 && output != NULL) {
		status = copy_to_user_access64(&access, &peer, sizeof(peer));
	}
	user_access_end64(&access);
	return status != 0 ? status : fd;
}

/* Caller holds irq-save. */
static int connect_local64(struct SOCKET64 *socket, struct SOCKET64 *listener)
{
	struct SOCKET64 *incoming;
	int status = socket64_allocate(socket->domain, socket->type, &incoming);

	if (status != 0) { return status; }
	status = link64(socket, incoming);
	if (status != 0) {
		socket64_free(incoming);
		return status;
	}
	incoming->peer = socket->name;
	incoming->name = socket->peer = listener->name;
	socket64_queue(listener, incoming);
	return 0;
}

static int64_t connect64(struct PROCESS64 *process, struct UNIX_FILE64 *ofd,
	const struct UNIX_ADDRESS64 *address)
{
	struct SOCKET64 *socket = ofd->socket;
	const uint64_t start = unix_ticks64();
	struct UNIX_FILE64 file;
	int status, done = 0;

	if (socket->domain == UNIX64_AF_INET) { return inet64_connect(ofd, address); }
	status = process_file_open_private64(process, &file, address->path,
		FILE_WRITING64 | FD64_OPEN_SOCKET64);
	/* On other filesystems, which do not know the flag, nobody listens. */
	if (status == -22) {
		status = process_file_open_private64(process, &file, address->path, FILE_WRITING64);
	}
	if (status != 0) { return status; }
	while (status == 0 && !done) {
		uint64_t irq = platform_irq_save64();
		struct SOCKET64 *listener = NULL;

		for (size_t i = 0; i < SOCKET64_MAX && listener == NULL; i++) {
			if (sockets64[i].used && sockets64[i].listening && file.node != NULL &&
				vfs_node_same64(sockets64[i].node, file.node)) { listener = &sockets64[i]; }
		}
		if (socket->connected || socket->listening) {
			status = socket->connected ? -106 : -22;
		} else if (listener == NULL) {
			status = -111;
		} else if (listener->waiting < listener->backlog) {
			status = connect_local64(socket, listener);
			done = 1;
		} else {
			status = ofd->flags & PROCESS_FILE_NONBLOCK64 ? -11 :
				pipe64_wait(listener, start, socket->send_ticks);
		}
		platform_irq_restore64(irq);
	}
	process_file_close_private64(&file);
	return status;
}

static int64_t shutdown64(struct SOCKET64 *socket, uint64_t how)
{
	uint64_t irq;

	if (how > UNIX64_SHUT_BOTH) { return -22; }
	irq = platform_irq_save64();
	if (!socket->connected) {
		platform_irq_restore64(irq);
		return -107;
	}
	if (socket->domain == UNIX64_AF_INET) {
		inet64_shutdown(socket, how);
	} else {
		if (how != UNIX64_SHUT_WRITE) { pipe64_shut(socket->in, PIPE64_READER); }
		if (how != UNIX64_SHUT_READ) { pipe64_shut(socket->out, PIPE64_WRITER); }
	}
	platform_irq_restore64(irq);
	return 0;
}

static int64_t receive64(struct UNIX_FILE64 *file, void *buffer, size_t size,
	unsigned int flags, struct UNIX_ADDRESS64 *address, uint32_t *result_flags)
{
	struct SOCKET64 *socket = file->socket;

	if (socket->domain == UNIX64_AF_INET) {
		return inet64_receive(file, buffer, size, flags, address, result_flags);
	}
	if (!socket->connected) { return -107; }
	return pipe64_read(socket->in, buffer, size, flags, socket->receive_ticks);
}

static int64_t send64(struct UNIX_FILE64 *file, const void *buffer, size_t size,
	unsigned int flags, const struct UNIX_ADDRESS64 *address)
{
	struct SOCKET64 *socket = file->socket;

	if (socket->domain == UNIX64_AF_INET) {
		return inet64_send(file, buffer, size, flags, address);
	}
	if (!socket->connected) { return -107; }
	return pipe64_write(socket->out, buffer, size, flags, socket->send_ticks);
}

static int64_t message64(struct UNIX_FILE64 *file, struct UNIX_MESSAGE64 *user, uint64_t wire,
	int sending)
{
	struct USER_ACCESS64 record = {0}, access = {0};
	unsigned int flags = file->flags & PIPE64_NONBLOCK;
	struct UNIX_MESSAGE64 message;
	void *snapshot;
	int64_t result;

	if (wire & ~(uint64_t) (UNIX64_MSG_PEEK | UNIX64_MSG_DONTWAIT | UNIX64_MSG_WAITALL |
		UNIX64_MSG_NOSIGNAL)) { return -95; }
	if (wire & UNIX64_MSG_PEEK) { flags |= PIPE64_PEEK; }
	if (wire & UNIX64_MSG_DONTWAIT) { flags |= PIPE64_NONBLOCK; }
	if (wire & UNIX64_MSG_WAITALL) { flags |= PIPE64_WAITALL; }
	if (wire & UNIX64_MSG_NOSIGNAL) { flags |= PIPE64_NOSIGNAL; }
	result = copy_from_user64(&message, user, sizeof(message));
	if (result != 0) { return result; }
	if (message.size > INT64_MAX) { return -22; }
	snapshot = process64_io_buffer(message.size);
	if (snapshot == NULL) { return -12; }
	if (sending) {
		const struct UNIX_ADDRESS64 *to = NULL;

		if (message.address.family != 0) {
			if (file->socket->type != UNIX64_SOCK_DATAGRAM) {
				return file->socket->connected ? -106 : -95;
			}
			if (message.address.family != file->socket->domain) { return -97; }
			to = &message.address;
		}
		if (message.size != 0 && copy_from_user64(snapshot, (const void *) message.buffer,
			message.size) != 0) { return -14; }
		return send64(file, snapshot, message.size, flags, to);
	}
	result = user_access_begin64(&record, user, sizeof(message), USER_WRITE64);
	if (result == 0 && message.size != 0) {
		result = user_access_begin64(&access, (void *) message.buffer, message.size,
			USER_WRITE64);
	}
	message.address = (struct UNIX_ADDRESS64) {0};
	message.flags = 0;
	if (result == 0) {
		result = receive64(file, snapshot, message.size, flags, &message.address,
			&message.flags);
	}
	if (result >= 0) {
		if ((result != 0 && copy_to_user_access64(&access, snapshot, (size_t) result) != 0) ||
			copy_to_user_access64(&record, &message, sizeof(message)) != 0) { result = -14; }
	}
	user_access_end64(&access);
	user_access_end64(&record);
	return result;
}

static int64_t option64(struct SOCKET64 *socket, uint64_t option, void *user, uint64_t writing)
{
	uint64_t *ticks = option == UNIX64_SO_RECEIVE_TIMEOUT ? &socket->receive_ticks :
		option == UNIX64_SO_SEND_TIMEOUT ? &socket->send_ticks : NULL;
	int64_t value;

	if (writing) {
		if (copy_from_user64(&value, user, sizeof(value)) != 0) { return -14; }
		if (ticks == NULL) {
			uint64_t irq = platform_irq_save64();
			int status = socket->domain != UNIX64_AF_INET ? -92 :
				inet64_option(socket, option, &value, 1);

			platform_irq_restore64(irq);
			return status;
		}
		if (value < 0) { return -33; }
		/* The current tick is partly over, so one more. */
		*ticks = value == 0 ? 0 : (uint64_t) value / 10 + (value % 10 != 0) + 1;
		return 0;
	}
	switch (option) {
	case UNIX64_SO_ERROR: {
		uint64_t irq = platform_irq_save64();

		value = -(int64_t) socket->error;
		socket->error = 0;
		platform_irq_restore64(irq);
		break;
	}
	case UNIX64_SO_TYPE: value = socket->type; break;
	case UNIX64_SO_DOMAIN: value = socket->domain; break;
	case UNIX64_SO_LISTENING: value = socket->listening; break;
	default:
		if (ticks != NULL) {
			value = *ticks == 0 ? 0 : (int64_t) (*ticks - 1) * 10;
		} else if (socket->domain != UNIX64_AF_INET ||
			inet64_option(socket, option, &value, 0) != 0) {
			return -92;
		}
	}
	return copy_to_user64(user, &value, sizeof(value));
}

static int64_t name64(struct SOCKET64 *socket, void *user, uint64_t peer)
{
	struct UNIX_ADDRESS64 address;
	uint64_t irq = platform_irq_save64();
	int status = peer && !socket->connected ? -107 : 0;

	address = peer ? socket->peer : socket->name;
	platform_irq_restore64(irq);
	return status != 0 ? status : copy_to_user64(user, &address, sizeof(address));
}

static int64_t held_call64(struct PROCESS64 *process, struct UNIX_FILE64 *file,
	uint64_t number, uint64_t a1, uint64_t a2, uint64_t a3)
{
	struct UNIX_ADDRESS64 address;

	switch (number) {
	case UNIX64_SYS_BIND: case UNIX64_SYS_CONNECT:
		if (copy_from_user64(&address, (const void *) a1, sizeof(address)) != 0) {
			return -14;
		}
		if (address.family != file->socket->domain && (address.family != 0 ||
			file->socket->type != UNIX64_SOCK_DATAGRAM || number == UNIX64_SYS_BIND)) {
			return -97;
		}
		if (address.path[sizeof(address.path) - 1] != '\0') { return -22; }
		return number == UNIX64_SYS_BIND ? bind64(process, file->socket, &address) :
			connect64(process, file, &address);
	case UNIX64_SYS_LISTEN: return listen64(file->socket, (int64_t) a1);
	case UNIX64_SYS_ACCEPT: return accept64(process, file, (void *) a1, a2);
	case UNIX64_SYS_SHUTDOWN: return shutdown64(file->socket, a1);
	case UNIX64_SYS_SEND: case UNIX64_SYS_RECEIVE:
		return message64(file, (struct UNIX_MESSAGE64 *) a1, a2, number == UNIX64_SYS_SEND);
	case UNIX64_SYS_SOCKET_NAME: return name64(file->socket, (void *) a1, a2);
	default: return option64(file->socket, a1, (void *) a2, a3);
	}
}

int64_t socket64_call(struct PROCESS64 *process, uint64_t number, uint64_t a0,
	uint64_t a1, uint64_t a2, uint64_t a3)
{
	struct PROCESS64_FILE held = {0};
	int64_t result;

	if (number == UNIX64_SYS_SOCKET) { return create64(process, a0, a1, a2, NULL); }
	if (number == UNIX64_SYS_SOCKETPAIR) {
		if (a0 != UNIX64_AF_LOCAL) { return a0 == UNIX64_AF_INET ? -95 : -97; }
		return a3 == 0 ? -14 : create64(process, a0, a1, a2, (void *) a3);
	}
	result = process_file_hold64(process, a0, &held);
	if (result != 0) { return result; }
	result = held.shared->socket == NULL ? -88 :
		held_call64(process, held.shared, number, a1, a2, a3);
	process_file_close64(&held);
	return result;
}

static int64_t socket_read64(struct UNIX_FILE64 *file, void *buffer, size_t size)
{
	return receive64(file, buffer, size, file->flags & PIPE64_NONBLOCK, NULL, NULL);
}

static int64_t socket_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size)
{
	return send64(file, buffer, size, file->flags & PIPE64_NONBLOCK, NULL);
}

static int socket_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info)
{
	*info = (struct FILE_INFO64) {
		.identity64 = SOCKET_IDENTITY64 | (uint64_t) (file->socket - sockets64),
		.flags64 = FILE_SOCKET64,
	};
	return 0;
}

static void socket_release64(struct UNIX_FILE64 *file)
{
	uint64_t irq = platform_irq_save64();

	socket64_free(file->socket);
	/* Not inside socket64_free(), which lwIP's callbacks use as well. */
	net64_settle();
	platform_irq_restore64(irq);
}

static int socket_poll64(const struct UNIX_FILE64 *file)
{
	const struct SOCKET64 *socket = file->socket;
	int ended, broken;

	if (socket->listening) { return socket->pending != NULL ? UNIX64_POLLIN : 0; }
	if (socket->domain == UNIX64_AF_INET) { return inet64_poll(socket); }
	if (!socket->connected) { return UNIX64_POLLOUT | UNIX64_POLLHUP; }
	ended = !socket->in->open[PIPE64_WRITER] || !socket->in->open[PIPE64_READER];
	broken = !socket->out->open[PIPE64_WRITER] || !socket->out->open[PIPE64_READER];
	return (ended || socket->in->count > 0 ? UNIX64_POLLIN : 0) |
		(broken || PIPE64_CAPACITY - socket->out->count >= PIPE64_ATOMIC ?
		UNIX64_POLLOUT : 0) | (ended && broken ? UNIX64_POLLHUP : 0);
}

const struct PROCESS_FILE_OPS64 socket64_ops = {
	.read = socket_read64,
	.write = socket_write64,
	.stat = socket_stat64,
	.release = socket_release64,
	.poll = socket_poll64,
};
