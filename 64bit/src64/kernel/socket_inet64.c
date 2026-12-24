/* TCP and UDP sockets on lwIP's raw API.
 *
 * lwIP calls back under irq-save, from the tick or from inside a system call, and
 * may end a connection there: whoever sleeps looks at `pcb` and `error` again. A
 * stream keeps what arrived in its pipe and opens the window as it is read, so the
 * pipe always has room for what the peer may send. A UDP socket's pipe holds whole
 * datagrams, each after a DATAGRAM64.
 */
#include <arch/platform64.h>
#include <credentials64.h>
#include <kstring64.h>
#include <net64.h>
#include <signal64.h>
#include <socket64.h>
#include <unix_wait64.h>

#include "lwip/ip.h"
#include "lwip/pbuf.h"
#include "lwip/stats.h"
#include "lwip/tcp.h"
#include "lwip/udp.h"

#define DATAGRAM_MAX64 65507U
#define PORTS_RESERVED64 1024U
/* Streams leave this much of the heap to acknowledgements and to what loopback
 * copies: without those nothing they sent would ever be freed.
 */
#define HEAP_RESERVE64 (MEM_SIZE / 4)
#define OPTION64(option) (1U << (option))

struct DATAGRAM64 {
	uint32_t address;
	uint16_t port;
	uint16_t size;
};

_Static_assert(TCP_WND <= PIPE64_CAPACITY, "a window fits the pipe");
_Static_assert(DATAGRAM_MAX64 + sizeof(struct DATAGRAM64) <= PIPE64_CAPACITY,
	"a datagram fits the pipe");

static int error64(err_t error)
{
	switch (error) {
	case ERR_OK: return 0;
	case ERR_MEM: return -105;
	case ERR_BUF: return -99;
	case ERR_RTE: return -101;
	case ERR_USE: return -98;
	case ERR_ISCONN: return -106;
	default: return -22;
	}
}

static int stream64(const struct SOCKET64 *socket)
{
	return socket->type == UNIX64_SOCK_STREAM;
}

/* Room for another part of a stream. */
static int heap_room64(void)
{
	return lwip_stats.mem.used < MEM_SIZE - HEAP_RESERVE64;
}

static int take_error64(struct SOCKET64 *socket)
{
	int error = socket->error;

	socket->error = 0;
	return error;
}

static void set_address64(struct UNIX_ADDRESS64 *address, const ip_addr_t *ip, uint16_t port)
{
	*address = (struct UNIX_ADDRESS64) {
		.family = UNIX64_AF_INET, .port = lwip_htons(port), .address = ip_addr_get_ip4_u32(ip),
	};
}

/* As before CONNECT. */
static void reset64(struct SOCKET64 *socket)
{
	if (!socket->bound) { socket->name.port = 0; socket->name.address = 0; }
	if (socket->in == NULL) { return; }
	pipe64_close(socket->in, PIPE64_READER);
	pipe64_close(socket->in, PIPE64_WRITER);
	socket->in = NULL;
}

/* The connection goes on, or not, without the socket: lwIP may free the pcb from
 * now on without telling.
 */
static void detach64(struct SOCKET64 *socket)
{
	struct tcp_pcb *pcb = socket->pcb;

	tcp_arg(pcb, NULL);
	tcp_recv(pcb, NULL);
	tcp_sent(pcb, NULL);
	tcp_err(pcb, NULL);
	tcp_poll(pcb, NULL, 0);
	socket->pcb = NULL;
}

/* lwIP has already freed the pcb. */
static void failed64(void *argument, err_t error)
{
	struct SOCKET64 *socket = argument;

	if (socket == NULL) { return; }
	socket->pcb = NULL;
	if (socket->connecting) {
		socket->connecting = 0;
		socket->error = error == ERR_RST ? -111 : -110;
		reset64(socket);
	} else {
		/* ERR_CLSD: ended both ways, as it should. */
		if (error != ERR_CLSD) { socket->error = error == ERR_ABRT ? -110 : -104; }
		pipe64_shut(socket->in, PIPE64_WRITER);
	}
	process64_wake_on64(socket);
}

static err_t received64(void *argument, struct tcp_pcb *pcb, struct pbuf *data, err_t error)
{
	struct SOCKET64 *socket = argument;

	(void) error;
	if (data == NULL) {
		pipe64_shut(socket->in, PIPE64_WRITER);
		/* What remains, resending our end and TIME_WAIT, is lwIP's alone. */
		if (socket->write_shut) { detach64(socket); }
		return ERR_OK;
	}
	for (const struct pbuf *part = data; part != NULL; part = part->next) {
		if (pipe64_write(socket->in, part->payload, part->len,
			PIPE64_NONBLOCK | PIPE64_NOSIGNAL, 0) < 0) {
			/* Nobody will read it. */
			tcp_recved(pcb, part->len);
		}
	}
	(void) pbuf_free(data);
	return ERR_OK;
}

static err_t room64(void *argument, struct tcp_pcb *pcb, u16_t size)
{
	(void) pcb;
	(void) size;
	process64_wake_on64(argument);
	return ERR_OK;
}

/* Twice a second: memory may be back that others had. */
static err_t retry64(void *argument, struct tcp_pcb *pcb)
{
	(void) pcb;
	process64_wake_on64(argument);
	return ERR_OK;
}

static err_t connected64(void *argument, struct tcp_pcb *pcb, err_t error)
{
	struct SOCKET64 *socket = argument;

	(void) pcb;
	(void) error;
	socket->connecting = 0;
	socket->connected = socket->unreported = 1;
	process64_wake_on64(socket);
	return ERR_OK;
}

static void apply_options64(struct SOCKET64 *socket)
{
	static const struct { uint32_t option; u8_t bit; } common[] = {
		{UNIX64_SO_REUSE_ADDRESS, SOF_REUSEADDR}, {UNIX64_SO_KEEP_ALIVE, SOF_KEEPALIVE},
		{UNIX64_SO_BROADCAST, SOF_BROADCAST},
	};
	struct ip_pcb *pcb = socket->pcb;

	if (pcb == NULL) { return; }
	for (size_t i = 0; i < sizeof(common) / sizeof(common[0]); i++) {
		if (socket->options & OPTION64(common[i].option)) {
			ip_set_option(pcb, common[i].bit);
		} else {
			ip_reset_option(pcb, common[i].bit);
		}
	}
	/* A tcp_pcb_listen has no such flag; what it accepts takes the option over. */
	if (!stream64(socket) || socket->listening) { return; }
	if (socket->options & OPTION64(UNIX64_SO_NO_DELAY)) {
		tcp_nagle_disable((struct tcp_pcb *) socket->pcb);
	} else {
		tcp_nagle_enable((struct tcp_pcb *) socket->pcb);
	}
}

static void attach64(struct SOCKET64 *socket, struct tcp_pcb *pcb)
{
	socket->pcb = pcb;
	tcp_arg(pcb, socket);
	tcp_recv(pcb, received64);
	tcp_sent(pcb, room64);
	tcp_err(pcb, failed64);
	tcp_poll(pcb, retry64, 1);
	apply_options64(socket);
}

/* A datagram that finds no room is lost, as on the wire. */
static void arrived64(void *argument, struct udp_pcb *pcb, struct pbuf *data,
	const ip_addr_t *address, u16_t port)
{
	struct SOCKET64 *socket = argument;
	struct PIPE64 *pipe = socket->in;
	struct DATAGRAM64 header = {
		ip_addr_get_ip4_u32(address), lwip_htons(port), data->tot_len
	};

	(void) pcb;
	if (pipe->open[PIPE64_READER] &&
		PIPE64_CAPACITY - pipe->count >= sizeof(header) + data->tot_len) {
		(void) pipe64_write(pipe, &header, sizeof(header),
			PIPE64_NONBLOCK | PIPE64_NOSIGNAL, 0);
		for (const struct pbuf *part = data; part != NULL; part = part->next) {
			(void) pipe64_write(pipe, part->payload, part->len,
				PIPE64_NONBLOCK | PIPE64_NOSIGNAL, 0);
		}
	}
	(void) pbuf_free(data);
}

int inet64_create(struct SOCKET64 *socket)
{
	struct udp_pcb *pcb;
	int status;

	/* A stream gets its pcb when it needs one: a failed CONNECT takes it away. */
	if (stream64(socket)) { return 0; }
	status = pipe64_open(&socket->in);
	if (status != 0) { return status; }
	pcb = udp_new();
	if (pcb == NULL) { return -105; }
	socket->pcb = pcb;
	udp_recv(pcb, arrived64, socket);
	return 0;
}

static int bind_pcb64(struct SOCKET64 *socket, const ip_addr_t *ip, uint16_t port)
{
	if (!stream64(socket)) {
		struct udp_pcb *pcb = socket->pcb;
		int status = error64(udp_bind(pcb, ip, port));

		if (status == 0) { set_address64(&socket->name, &pcb->local_ip, pcb->local_port); }
		return status;
	}
	struct tcp_pcb *pcb = socket->pcb;
	int status = error64(tcp_bind(pcb, ip, port));

	if (status == 0) { set_address64(&socket->name, &pcb->local_ip, pcb->local_port); }
	return status;
}

/* A stream's pcb, new or not, bound again if BIND was called. */
static int stream_pcb64(struct SOCKET64 *socket)
{
	struct tcp_pcb *pcb;
	ip_addr_t ip;
	int status;

	if (socket->pcb != NULL) { return 0; }
	pcb = tcp_new();
	if (pcb == NULL) { return -105; }
	attach64(socket, pcb);
	if (!socket->bound) { return 0; }
	ip_addr_set_ip4_u32(&ip, socket->name.address);
	status = bind_pcb64(socket, &ip, lwip_ntohs(socket->name.port));
	if (status != 0) {
		detach64(socket);
		(void) tcp_close(pcb);
	}
	return status;
}

static int own_address64(const ip_addr_t *ip)
{
	struct netif *netif;

	if (ip_addr_isany(ip)) { return 1; }
	NETIF_FOREACH(netif) {
		if (ip4_addr_eq(ip_2_ip4(ip), netif_ip4_addr(netif))) { return 1; }
	}
	return 0;
}

int inet64_bind(struct SOCKET64 *socket, const struct UNIX_ADDRESS64 *address)
{
	const uint16_t port = lwip_ntohs(address->port);
	ip_addr_t ip;
	int status;

	ip_addr_set_ip4_u32(&ip, address->address);
	if (socket->bound || socket->connected || socket->connecting || socket->listening) {
		return -22;
	}
	if (port != 0 && port < PORTS_RESERVED64 &&
		credentials64_current()->uid[UNIX64_ID_EFFECTIVE] != 0) { return -13; }
	if (!own_address64(&ip)) { return -99; }
	status = stream64(socket) ? stream_pcb64(socket) : 0;
	if (status == 0) { status = bind_pcb64(socket, &ip, port); }
	if (status == 0) { socket->bound = 1; }
	return status;
}

static err_t incoming64(void *argument, struct tcp_pcb *pcb, err_t error)
{
	struct SOCKET64 *listener = argument, *socket;

	/* lwIP counts only those still alive: without this the dead would pile up. */
	if (pcb == NULL || error != ERR_OK || listener->waiting >= listener->backlog ||
		socket64_allocate(UNIX64_AF_INET, UNIX64_SOCK_STREAM, &socket) != 0) {
		return ERR_MEM;
	}
	if (pipe64_open(&socket->in) != 0) {
		socket64_free(socket);
		return ERR_MEM;
	}
	socket->options = listener->options;
	socket->connected = 1;
	attach64(socket, pcb);
	set_address64(&socket->name, &pcb->local_ip, pcb->local_port);
	set_address64(&socket->peer, &pcb->remote_ip, pcb->remote_port);
	tcp_backlog_delayed(pcb);
	socket64_queue(listener, socket);
	return ERR_OK;
}

void inet64_accepted(struct SOCKET64 *socket)
{
	if (socket->pcb != NULL) { tcp_backlog_accepted((struct tcp_pcb *) socket->pcb); }
}

int inet64_listen(struct SOCKET64 *socket)
{
	struct tcp_pcb *pcb;
	err_t error;
	int status;

	if (!stream64(socket)) { return -95; }
	if (socket->connected || socket->connecting) { return -22; }
	if (socket->listening) {
		tcp_backlog_set((struct tcp_pcb_listen *) socket->pcb, (u8_t) socket->backlog);
		return 0;
	}
	status = stream_pcb64(socket);
	if (status == 0 && !socket->bound) { status = bind_pcb64(socket, IP_ADDR_ANY, 0); }
	if (status != 0) { return status; }
	/* It frees the old pcb, unless it fails. */
	pcb = tcp_listen_with_backlog_and_err(socket->pcb, (u8_t) socket->backlog, &error);
	if (pcb == NULL) { return error64(error); }
	socket->pcb = pcb;
	socket->bound = 1;
	tcp_arg(pcb, socket);
	tcp_accept(pcb, incoming64);
	return 0;
}

static int connect_datagram64(struct SOCKET64 *socket, const struct UNIX_ADDRESS64 *address)
{
	struct udp_pcb *pcb = socket->pcb;
	const struct netif *netif;
	ip_addr_t ip;
	int status;

	/* No family: any peer again. */
	if (address->family == 0) {
		udp_disconnect(pcb);
		socket->connected = 0;
		return 0;
	}
	if (address->port == 0) { return -22; }
	ip_addr_set_ip4_u32(&ip, address->address);
	if (ip_addr_isany(&ip)) { ip_addr_set_loopback(0, &ip); }
	netif = ip_route(&pcb->local_ip, &ip);
	if (netif == NULL) { return -101; }
	status = error64(udp_connect(pcb, &ip, lwip_ntohs(address->port)));
	if (status != 0) { return status; }
	set_address64(&socket->name, ip_addr_isany(&pcb->local_ip) ? netif_ip_addr4(netif) :
		&pcb->local_ip, pcb->local_port);
	set_address64(&socket->peer, &ip, pcb->remote_port);
	socket->connected = 1;
	return 0;
}

static int start_connect64(struct SOCKET64 *socket, const struct UNIX_ADDRESS64 *address)
{
	struct tcp_pcb *pcb;
	ip_addr_t ip;
	int status = stream_pcb64(socket);

	if (status == 0) { status = pipe64_open(&socket->in); }
	if (status != 0) { return status; }
	pcb = socket->pcb;
	ip_addr_set_ip4_u32(&ip, address->address);
	if (ip_addr_isany(&ip)) { ip_addr_set_loopback(0, &ip); }
	status = error64(tcp_connect(pcb, &ip, lwip_ntohs(address->port), connected64));
	if (status != 0) {
		/* lwIP keeps parts of the attempt in the pcb. */
		detach64(socket);
		(void) tcp_close(pcb);
		reset64(socket);
		return status;
	}
	socket->connecting = 1;
	set_address64(&socket->name, &pcb->local_ip, pcb->local_port);
	set_address64(&socket->peer, &ip, pcb->remote_port);
	net64_settle();
	return 0;
}

int inet64_connect(struct UNIX_FILE64 *file, const struct UNIX_ADDRESS64 *address)
{
	struct SOCKET64 *socket = file->socket;
	const uint64_t start = unix_ticks64();
	int status = 0, started = 0, done = 0;

	while (status == 0 && !done) {
		uint64_t irq = platform_irq_save64();

		if (!stream64(socket)) {
			status = connect_datagram64(socket, address);
			done = 1;
		} else if (socket->listening || address->family == 0) {
			status = -22;
		} else if (socket->connected) {
			/* A nonblocking or interrupted CONNECT is asked again for its result. */
			status = socket->unreported ? 0 : -106;
			socket->unreported = 0;
			done = 1;
		} else if (socket->connecting) {
			if (file->flags & PROCESS_FILE_NONBLOCK64) {
				status = started ? -115 : -114;
			} else {
				status = pipe64_wait(socket, start, socket->send_ticks);
				if (status == -11) { status = -115; }
			}
		} else if (started || socket->error != 0) {
			/* Another thread may have taken the error. */
			status = take_error64(socket);
			if (status == 0) { status = -103; }
		} else {
			status = start_connect64(socket, address);
			started = 1;
		}
		platform_irq_restore64(irq);
	}
	return status;
}

void inet64_shutdown(struct SOCKET64 *socket, uint64_t how)
{
	if (how != UNIX64_SHUT_WRITE) { pipe64_shut(socket->in, PIPE64_READER); }
	if (how == UNIX64_SHUT_READ || socket->write_shut) { return; }
	socket->write_shut = 1;
	if (stream64(socket) && socket->pcb != NULL) {
		(void) tcp_shutdown((struct tcp_pcb *) socket->pcb, 0, 1);
		/* As in received64(): with the peer's end already here, this was the last. */
		if (!socket->in->open[PIPE64_WRITER] && socket->pcb != NULL) { detach64(socket); }
		net64_settle();
	}
	process64_wake_on64(socket);
}

/* Caller holds irq-save. 0 once a stream can carry data, 1 after a wait. */
static int ready64(struct SOCKET64 *socket, unsigned int flags, uint64_t start, uint64_t ticks)
{
	int status;

	if (socket->connected) { return 0; }
	if (!socket->connecting) { return socket->error != 0 ? take_error64(socket) : -107; }
	if (flags & PIPE64_NONBLOCK) { return -11; }
	status = pipe64_wait(socket, start, ticks);
	return status != 0 ? status : 1;
}

/* Caller holds irq-save. The bytes that lwIP took, 0 after a wait. `partial`: some
 * went before, so the next call reports the error.
 */
static int send_part64(struct SOCKET64 *socket, const uint8_t *buffer, size_t size,
	unsigned int flags, uint64_t start, int partial)
{
	int status = ready64(socket, flags, start, socket->send_ticks);
	struct tcp_pcb *pcb = socket->pcb;
	uint16_t part;

	if (status != 0) { return status < 0 ? status : 0; }
	if (socket->error != 0) { return partial ? socket->error : take_error64(socket); }
	if (pcb == NULL || socket->write_shut) {
		if (!partial && !(flags & PIPE64_NOSIGNAL)) {
			signal64_send_thread(process64_current_thread(), UNIX64_SIGPIPE);
		}
		return -32;
	}
	part = tcp_sndbuf(pcb) < PIPE64_ATOMIC ? tcp_sndbuf(pcb) : PIPE64_ATOMIC;
	if (part > size) { part = (uint16_t) size; }
	if (part != 0 && heap_room64() && tcp_write(pcb, buffer, part, TCP_WRITE_FLAG_COPY |
		(part < size ? TCP_WRITE_FLAG_MORE : 0)) == ERR_OK) {
		(void) tcp_output(pcb);
		net64_settle();
		return part;
	}
	/* Room comes with an acknowledgement, memory perhaps with retry64(). */
	(void) tcp_output(pcb);
	return flags & PIPE64_NONBLOCK ? -11 : pipe64_wait(socket, start, socket->send_ticks);
}

static int64_t send_datagram64(struct SOCKET64 *socket, const void *buffer, size_t size,
	unsigned int flags, const struct UNIX_ADDRESS64 *address)
{
	struct udp_pcb *pcb = socket->pcb;
	struct pbuf *packet;
	uint64_t irq;
	err_t error = ERR_MEM;
	ip_addr_t ip;

	if (size > DATAGRAM_MAX64) { return -90; }
	irq = platform_irq_save64();
	if (address == NULL && socket->connected) { address = &socket->peer; }
	if (address == NULL || address->port == 0 || socket->write_shut) {
		int status = address == NULL ? -89 : address->port == 0 ? -22 : -32;

		if (status == -32 && !(flags & PIPE64_NOSIGNAL)) {
			signal64_send_thread(process64_current_thread(), UNIX64_SIGPIPE);
		}
		platform_irq_restore64(irq);
		return status;
	}
	ip_addr_set_ip4_u32(&ip, address->address);
	if (ip_addr_isany(&ip)) { ip_addr_set_loopback(0, &ip); }
	packet = pbuf_alloc(PBUF_TRANSPORT, (u16_t) size, PBUF_RAM);
	if (packet != NULL) {
		if (size != 0) { (void) pbuf_take(packet, buffer, (u16_t) size); }
		error = udp_sendto(pcb, packet, &ip, lwip_ntohs(address->port));
		(void) pbuf_free(packet);
		if (!socket->connected) { set_address64(&socket->name, &pcb->local_ip, pcb->local_port); }
		net64_settle();
	}
	platform_irq_restore64(irq);
	/* Broadcast without the option. */
	return error == ERR_OK ? (int64_t) size : error == ERR_VAL ? -13 : error64(error);
}

int64_t inet64_send(struct UNIX_FILE64 *file, const void *buffer, size_t size,
	unsigned int flags, const struct UNIX_ADDRESS64 *address)
{
	const uint64_t start = unix_ticks64();
	size_t done = 0;

	if (!stream64(file->socket)) {
		return send_datagram64(file->socket, buffer, size, flags, address);
	}
	while (done < size) {
		uint64_t irq = platform_irq_save64();
		int status = send_part64(file->socket, (const uint8_t *) buffer + done, size - done,
			flags, start, done != 0);

		platform_irq_restore64(irq);
		if (status < 0) { return done != 0 ? (int64_t) done : status; }
		done += (size_t) status;
	}
	return (int64_t) done;
}

/* Without moving the pipe's head. */
static void look64(const struct PIPE64 *pipe, uint32_t skip, void *buffer, uint32_t size)
{
	uint32_t at = (pipe->head + skip) % PIPE64_CAPACITY;
	uint32_t first = size < PIPE64_CAPACITY - at ? size : PIPE64_CAPACITY - at;

	memcpy(buffer, pipe->buffer + at, first);
	memcpy((uint8_t *) buffer + first, pipe->buffer, size - first);
}

static int64_t receive_datagram64(struct SOCKET64 *socket, void *buffer, size_t size,
	unsigned int flags, struct UNIX_ADDRESS64 *address, uint32_t *result_flags)
{
	const uint64_t start = unix_ticks64();
	struct PIPE64 *pipe = socket->in;
	struct DATAGRAM64 header;
	int64_t result = 0;
	int again = 1;

	while (again && result == 0) {
		uint64_t irq = platform_irq_save64();

		again = 0;
		if (!pipe->open[PIPE64_READER]) {
			result = 0;
		} else if (pipe->count != 0) {
			look64(pipe, 0, &header, sizeof(header));
			result = header.size < size ? header.size : (int64_t) size;
			look64(pipe, sizeof(header), buffer, (uint32_t) result);
			if (!(flags & PIPE64_PEEK)) {
				pipe->head = (pipe->head + sizeof(header) + header.size) % PIPE64_CAPACITY;
				pipe->count -= (uint32_t) sizeof(header) + header.size;
			}
			if (address != NULL) {
				*address = (struct UNIX_ADDRESS64) {
					.family = UNIX64_AF_INET, .port = header.port, .address = header.address,
				};
			}
			if (result_flags != NULL && header.size > size) {
				*result_flags = UNIX64_MSG_TRUNCATED;
			}
		} else {
			again = 1;
			result = flags & PIPE64_NONBLOCK ? -11 :
				pipe64_wait(&pipe->open[PIPE64_WRITER], start, socket->receive_ticks);
		}
		platform_irq_restore64(irq);
	}
	return result;
}

/* In parts even for WAITALL: the peer may send no more than has been read. */
static int64_t receive_stream64(struct SOCKET64 *socket, void *buffer, size_t size,
	unsigned int flags)
{
	const uint64_t start = unix_ticks64();
	const int all = (flags & PIPE64_WAITALL) && !(flags & PIPE64_PEEK);
	size_t done = 0;
	int64_t part;
	uint64_t irq;

	do {
		irq = platform_irq_save64();
		part = ready64(socket, flags, start, socket->receive_ticks);
		platform_irq_restore64(irq);
	} while (part > 0);
	if (part < 0) { return part; }
	do {
		part = pipe64_read(socket->in, (uint8_t *) buffer + done, size - done,
			flags & ~PIPE64_WAITALL, socket->receive_ticks);
		if (part > 0) { done += (size_t) part; }
		if (part > 0 && !(flags & PIPE64_PEEK)) {
			irq = platform_irq_save64();
			if (socket->pcb != NULL) {
				tcp_recved((struct tcp_pcb *) socket->pcb, (u16_t) part);
				net64_settle();
			}
			platform_irq_restore64(irq);
		}
	} while (all && part > 0 && done < size);
	if (done != 0 || part != 0 || size == 0) { return done != 0 ? (int64_t) done : part; }
	irq = platform_irq_save64();
	part = take_error64(socket);
	platform_irq_restore64(irq);
	return part;
}

int64_t inet64_receive(struct UNIX_FILE64 *file, void *buffer, size_t size,
	unsigned int flags, struct UNIX_ADDRESS64 *address, uint32_t *result_flags)
{
	return stream64(file->socket) ? receive_stream64(file->socket, buffer, size, flags) :
		receive_datagram64(file->socket, buffer, size, flags, address, result_flags);
}

int inet64_option(struct SOCKET64 *socket, uint64_t option, int64_t *value, int writing)
{
	const uint32_t bit = OPTION64(option & 31U);

	if (option == UNIX64_SO_RECEIVE_BUFFER || option == UNIX64_SO_SEND_BUFFER) {
		if (!writing) {
			*value = !stream64(socket) ? PIPE64_CAPACITY :
				option == UNIX64_SO_SEND_BUFFER ? TCP_SND_BUF : TCP_WND;
		}
		return 0;
	}
	if (option < UNIX64_SO_REUSE_ADDRESS || option > UNIX64_SO_NO_DELAY ||
		(option == UNIX64_SO_NO_DELAY && !stream64(socket))) { return -92; }
	if (!writing) {
		*value = (socket->options & bit) != 0;
		return 0;
	}
	socket->options = *value != 0 ? socket->options | bit : socket->options & ~bit;
	apply_options64(socket);
	return 0;
}

int inet64_poll(const struct SOCKET64 *socket)
{
	int ready = socket->error != 0 ? UNIX64_POLLERR : 0;
	const struct tcp_pcb *pcb = socket->pcb;
	int ended, broken;

	if (!stream64(socket)) {
		return ready | UNIX64_POLLOUT | (socket->in->count != 0 ||
			!socket->in->open[PIPE64_READER] ? UNIX64_POLLIN : 0);
	}
	if (socket->connecting) { return 0; }
	if (!socket->connected) {
		return ready | UNIX64_POLLOUT | UNIX64_POLLHUP | (ready ? UNIX64_POLLIN : 0);
	}
	ended = !socket->in->open[PIPE64_WRITER] || !socket->in->open[PIPE64_READER];
	broken = pcb == NULL || socket->write_shut;
	return ready | (ended || socket->in->count != 0 ? UNIX64_POLLIN : 0) |
		(broken || (heap_room64() && tcp_sndbuf(pcb) >= PIPE64_ATOMIC &&
		tcp_sndqueuelen(pcb) < TCP_SND_QUEUELEN / 2) ? UNIX64_POLLOUT : 0) |
		(ended && broken ? UNIX64_POLLHUP : 0);
}

/* A stream with unread data ends with a reset, otherwise what was sent still goes
 * out.
 */
void inet64_free(struct SOCKET64 *socket)
{
	struct tcp_pcb *pcb = socket->pcb;

	if (pcb == NULL) {
		/* lwIP has it no more. */
	} else if (!stream64(socket)) {
		udp_remove(socket->pcb);
	} else if (socket->listening) {
		tcp_arg(pcb, NULL);
		(void) tcp_close(pcb);
	} else {
		detach64(socket);
		if (tcp_close(pcb) != ERR_OK) { tcp_abort(pcb); }
	}
	socket->pcb = NULL;
	reset64(socket);
}
