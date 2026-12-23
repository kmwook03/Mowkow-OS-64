#ifndef MOWKOW64_VFS_USER64_H
#define MOWKOW64_VFS_USER64_H

/* Who runs the VFS under test, and when. */
#include <credentials64.h>
#include <unix_wait64.h>

static struct UNIX_CREDENTIALS64 user64;
static int64_t now64 = 1000;

const struct UNIX_CREDENTIALS64 *credentials64_current(void) { return &user64; }
int64_t unix_seconds64(void) { return now64; }
int credentials64_in_group(uint32_t gid)
{
	return user64.gid[UNIX64_ID_EFFECTIVE] == gid ||
		(user64.group_count != 0 && user64.groups[0] == gid);
}

/* `group` is a supplementary one; 0 is none. */
static inline void become64(uint32_t uid, uint32_t gid, uint32_t group)
{
	user64 = (struct UNIX_CREDENTIALS64) {
		.uid = {uid, uid, uid}, .gid = {gid, gid, gid},
		.group_count = group != 0, .groups = {group},
	};
}

#endif
