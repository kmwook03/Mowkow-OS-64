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

#endif
