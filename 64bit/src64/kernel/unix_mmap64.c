/* mmap, munmap and mprotect for UNIX processes. */
#include <uapi/unix64.h>
#include <unix_mmap64.h>

/* Whole pages of the window, or -EINVAL. */
static int round_span64(uint64_t address, uint64_t *size)
{
	if (address % USER_PAGE_SIZE64 != 0 || *size > UNIX_MAP_END64) { return -22; }
	*size = (*size + USER_PAGE_SIZE64 - 1) & ~(uint64_t) (USER_PAGE_SIZE64 - 1);
	return 0;
}

/* Write implies read on both CPUs, and execute does here. */
static int permissions64(uint64_t protection, unsigned int *permissions)
{
	const uint64_t both = UNIX64_PROT_WRITE | UNIX64_PROT_EXEC;

	if (protection & ~(both | UNIX64_PROT_READ)) { return -22; }
	if ((protection & both) == both) { return -95; }
	*permissions = protection == 0 ? 0 : USER_READ64 |
		(protection & UNIX64_PROT_WRITE ? USER_WRITE64 : 0) |
		(protection & UNIX64_PROT_EXEC ? USER_EXEC64 : 0);
	return 0;
}

int64_t unix_mmap64(struct PROCESS64 *process, uint64_t address, uint64_t size,
	uint64_t protection, uint64_t flags)
{
	const uint64_t sharing = flags & (UNIX64_MAP_SHARED | UNIX64_MAP_PRIVATE);
	struct PROCESS_IMAGE64 *memory = process->memory;
	struct USER_BACKING64 *backing;
	unsigned int permissions, kind = 0;
	uintptr_t place = 0;
	int status;

	if ((sharing != UNIX64_MAP_SHARED && sharing != UNIX64_MAP_PRIVATE) || size == 0 ||
		(flags & ~(sharing | UNIX64_MAP_FIXED | UNIX64_MAP_ANONYMOUS))) { return -22; }
	if (!(flags & UNIX64_MAP_ANONYMOUS)) { return -19; }
	if (size > UNIX_MAP_END64) { return -12; }
	if (!(flags & UNIX64_MAP_FIXED)) { address -= address % USER_PAGE_SIZE64; }
	status = round_span64(address, &size);
	if (status == 0) { status = permissions64(protection, &permissions); }
	if (status != 0) { return status; }
	if (sharing == UNIX64_MAP_SHARED) { kind |= USER_MAP_SHARED64; }
	if (flags & UNIX64_MAP_FIXED) { kind |= USER_MAP_FIXED64; }
	status = address_space_backing64(size, &backing);
	if (status != 0) { return status; }
	(void) mutex64_lock(&memory->mm_mutex);
	status = address_space_place64(memory->space, address, backing, 0, size,
		permissions, kind, &place);
	(void) mutex64_unlock(&memory->mm_mutex);
	(void) user_backing_unpin64(backing);
	/* What FIXED replaced, or all of it after a failure. */
	(void) address_space_reclaim64();
	return status != 0 ? status : (int64_t) place;
}

int unix_munmap64(struct PROCESS64 *process, uint64_t address, uint64_t size)
{
	struct PROCESS_IMAGE64 *memory = process->memory;
	int status = size == 0 ? -22 : round_span64(address, &size);

	if (status != 0) { return status; }
	(void) mutex64_lock(&memory->mm_mutex);
	status = address_space_unmap64(memory->space, address, size);
	(void) mutex64_unlock(&memory->mm_mutex);
	(void) address_space_reclaim64();
	return status;
}

int unix_mprotect64(struct PROCESS64 *process, uint64_t address, uint64_t size,
	uint64_t protection)
{
	struct PROCESS_IMAGE64 *memory = process->memory;
	unsigned int permissions;
	int status = round_span64(address, &size);

	if (status == 0) { status = permissions64(protection, &permissions); }
	if (status != 0 || size == 0) { return status; }
	(void) mutex64_lock(&memory->mm_mutex);
	status = address_space_protect64(memory->space, address, size, permissions);
	(void) mutex64_unlock(&memory->mm_mutex);
	return status;
}
