#ifndef MOWKOW64_CREDENTIALS64_H
#define MOWKOW64_CREDENTIALS64_H

#include <stddef.h>
#include <stdint.h>
#include <uapi/unix64.h>

struct PROCESS64;

/* Take what the process is now for the calling thread's system call, which
 * keeps to it to the end whatever a sibling changes meanwhile.
 */
void credentials64_begin(void);
/* Of the current call; root's for legacy programs and the kernel itself. */
const struct UNIX_CREDENTIALS64 *credentials64_current(void);
/* access(): the rest of this call goes by the real IDs. */
void credentials64_use_real64(void);
/* The effective group or a supplementary one is `gid`. */
int credentials64_in_group(uint32_t gid);
/* The caller may signal `target`. IRQ-safe. */
int credentials64_may_signal(const struct PROCESS64 *target, unsigned int number);
/* The calls of uapi/unix64.h. */
int64_t credentials64_get(void *output);
int64_t credentials64_set_ids(uint64_t which, uint64_t real, uint64_t effective,
	uint64_t saved);
int64_t credentials64_set_groups(uint64_t count, const void *input);

#endif
