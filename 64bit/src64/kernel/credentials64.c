/* User and group IDs of UNIX processes. All zero is root. */
#include <arch/platform64.h>
#include <credentials64.h>
#include <kstring64.h>
#include <process64.h>
#include <user_access64.h>

#define KEEP64 UINT32_MAX

static const struct UNIX_CREDENTIALS64 root64;

void credentials64_begin(void)
{
	struct PROCESS_THREAD64 *thread = process64_current_thread();
	uint64_t irq = platform_irq_save64();

	thread->credentials = thread->process->credentials;
	platform_irq_restore64(irq);
}

const struct UNIX_CREDENTIALS64 *credentials64_current(void)
{
	const struct PROCESS_THREAD64 *thread = process64_current_thread();

	return thread != NULL ? &thread->credentials : &root64;
}

void credentials64_use_real64(void)
{
	struct UNIX_CREDENTIALS64 *self = &process64_current_thread()->credentials;

	self->uid[UNIX64_ID_EFFECTIVE] = self->uid[UNIX64_ID_REAL];
	self->gid[UNIX64_ID_EFFECTIVE] = self->gid[UNIX64_ID_REAL];
}

int credentials64_in_group(uint32_t gid)
{
	const struct UNIX_CREDENTIALS64 *self = credentials64_current();

	for (uint32_t i = 0; i < self->group_count; i++) {
		if (self->groups[i] == gid) { return 1; }
	}
	return self->gid[UNIX64_ID_EFFECTIVE] == gid;
}

int credentials64_may_signal(const struct PROCESS64 *target, unsigned int number)
{
	const struct UNIX_CREDENTIALS64 *self = credentials64_current();
	const uint32_t *theirs = target->credentials.uid;

	for (int i = UNIX64_ID_REAL; i <= UNIX64_ID_EFFECTIVE; i++) {
		if (self->uid[i] == theirs[UNIX64_ID_REAL] || self->uid[i] == theirs[UNIX64_ID_SAVED]) {
			return 1;
		}
	}
	return self->uid[UNIX64_ID_EFFECTIVE] == 0 ||
		(number == UNIX64_SIGCONT && process64_current()->sid == target->sid);
}

int64_t credentials64_get(void *output)
{
	return copy_to_user64(output, credentials64_current(), sizeof(root64)) != 0 ? -14 : 0;
}

int64_t credentials64_set_ids(uint64_t which, uint64_t real, uint64_t effective,
	uint64_t saved)
{
	const uint64_t wanted[3] = {real, effective, saved};
	struct UNIX_CREDENTIALS64 *owner = &process64_current()->credentials;
	uint32_t *ids, next[3];
	uint64_t irq;
	int status = 0;

	if (which > UNIX64_IDS_GROUP || (real | effective | saved) > UINT32_MAX) { return -22; }
	irq = platform_irq_save64();
	ids = which == UNIX64_IDS_GROUP ? owner->gid : owner->uid;
	for (int i = 0; i < 3; i++) {
		uint32_t id = (uint32_t) wanted[i];

		next[i] = id == KEEP64 ? ids[i] : id;
		if (owner->uid[UNIX64_ID_EFFECTIVE] != 0 && next[i] != ids[0] && next[i] != ids[1] &&
			next[i] != ids[2]) { status = -1; }
	}
	if (status == 0) { memcpy(ids, next, sizeof(next)); }
	platform_irq_restore64(irq);
	return status;
}

int64_t credentials64_set_groups(uint64_t count, const void *input)
{
	struct UNIX_CREDENTIALS64 *owner = &process64_current()->credentials;
	uint32_t groups[UNIX64_GROUPS_MAX] = {0};
	uint64_t irq;

	if (credentials64_current()->uid[UNIX64_ID_EFFECTIVE] != 0) { return -1; }
	if (count > UNIX64_GROUPS_MAX) { return -22; }
	if (count != 0 && copy_from_user64(groups, input, count * sizeof(groups[0])) != 0) {
		return -14;
	}
	for (uint64_t i = 0; i < count; i++) {
		if (groups[i] == KEEP64) { return -22; }
	}
	irq = platform_irq_save64();
	memcpy(owner->groups, groups, sizeof(groups));
	owner->group_count = (uint32_t) count;
	platform_irq_restore64(irq);
	return 0;
}
