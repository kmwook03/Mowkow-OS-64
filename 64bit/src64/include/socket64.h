#ifndef MOWKOW64_SOCKET64_H
#define MOWKOW64_SOCKET64_H

#include <pipe64.h>
#include <process_file64.h>
#include <uapi/unix64.h>

#define SOCKET64_MAX 64
#define SOCKET64_BACKLOG 16U

/* One endpoint. Its OFD owns it, or its listener until ACCEPT; irq-save guards
 * all of it. Sleepers wait on the object itself or on the pipes.
 */
struct SOCKET64 {
	int used;
	uint16_t domain;
	uint16_t type;
	int listening;
	int connected;
	/* Of a listener: how many may wait, how many do, and those. */
	unsigned int backlog;
	unsigned int waiting;
	struct SOCKET64 *pending;
	struct SOCKET64 *next;
	/* A connected stream reads one pipe and writes the other. */
	struct PIPE64 *in;
	struct PIPE64 *out;
	/* INET: lwIP's side of it, a tcp_pcb, tcp_pcb_listen or udp_pcb. NULL before it
	 * has one and after the connection has ended both ways or failed.
	 */
	void *pcb;
	int connecting;
	/* No CONNECT has yet returned that it is connected. */
	int unreported;
	int write_shut;
	/* BIND gave it `name`. */
	int bound;
	/* Bits 1 << UNIX64_SO_*. */
	uint32_t options;
	/* What ended it, a negative errno that one call reports. */
	int error;
	/* The socket file a local one is bound to; a reference. */
	struct VFS_NODE64 *node;
	struct UNIX_ADDRESS64 name;
	struct UNIX_ADDRESS64 peer;
	/* 0 for no limit. */
	uint64_t receive_ticks;
	uint64_t send_ticks;
};

extern const struct PROCESS_FILE_OPS64 socket64_ops;

/* The UNIX64_SYS_SOCKET* calls and those between them. Task context. */
int64_t socket64_call(struct PROCESS64 *process, uint64_t number, uint64_t a0,
	uint64_t a1, uint64_t a2, uint64_t a3);

/* A free one, or -ENFILE. Like all below: caller holds irq-save, never sleeps. */
int socket64_allocate(uint16_t domain, uint16_t type, struct SOCKET64 **result);
void socket64_free(struct SOCKET64 *socket);
/* At the end of a listener's queue. */
void socket64_queue(struct SOCKET64 *listener, struct SOCKET64 *incoming);

/* socket_inet64.c. Those with an OFD run in task context and may wait. */
int inet64_create(struct SOCKET64 *socket);
int inet64_bind(struct SOCKET64 *socket, const struct UNIX_ADDRESS64 *address);
int inet64_listen(struct SOCKET64 *socket);
void inet64_accepted(struct SOCKET64 *socket);
int inet64_connect(struct UNIX_FILE64 *file, const struct UNIX_ADDRESS64 *address);
void inet64_shutdown(struct SOCKET64 *socket, uint64_t how);
/* `address` is NULL or, for a datagram, whom to send to or who sent it. */
int64_t inet64_send(struct UNIX_FILE64 *file, const void *buffer, size_t size,
	unsigned int flags, const struct UNIX_ADDRESS64 *address);
int64_t inet64_receive(struct UNIX_FILE64 *file, void *buffer, size_t size,
	unsigned int flags, struct UNIX_ADDRESS64 *address, uint32_t *result_flags);
/* -ENOPROTOOPT for what is no INET option. */
int inet64_option(struct SOCKET64 *socket, uint64_t option, int64_t *value, int writing);
int inet64_poll(const struct SOCKET64 *socket);
void inet64_free(struct SOCKET64 *socket);

#endif
