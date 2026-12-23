#ifndef MOWKOW64_UNIX_MMAP64_H
#define MOWKOW64_UNIX_MMAP64_H

#include <process64.h>

/* The mapping calls of uapi/unix64.h, on the current process. Task context;
 * they may sleep on the image's mm_mutex but never on I/O while they hold it.
 * Files: file_map64.h.
 */
int64_t unix_mmap64(struct PROCESS64 *process, uint64_t address, uint64_t size,
	uint64_t protection, uint64_t flags, uint64_t fd, uint64_t offset);
int unix_munmap64(struct PROCESS64 *process, uint64_t address, uint64_t size);
int unix_mprotect64(struct PROCESS64 *process, uint64_t address, uint64_t size,
	uint64_t protection);
int unix_msync64(struct PROCESS64 *process, uint64_t address, uint64_t size, uint64_t flags);

#endif
