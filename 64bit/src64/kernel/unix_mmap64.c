/* mmap, munmap and mprotect for UNIX processes. */
#include <file_map64.h>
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

static int place64(struct PROCESS_IMAGE64 *memory, uint64_t address,
	struct USER_BACKING64 *backing, uint64_t offset, uint64_t size,
	unsigned int permissions, unsigned int kind, uintptr_t *place)
{
	int status;

	(void) mutex64_lock(&memory->mm_mutex);
	status = address_space_place64(memory->space, address, backing, offset, size,
		permissions, kind, place);
	(void) mutex64_unlock(&memory->mm_mutex);
	return status;
}

static int place_shared64(struct PROCESS_IMAGE64 *memory, uint64_t address,
	struct UNIX_FILE64 *file, uint64_t offset, uint64_t size,
	unsigned int permissions, unsigned int kind, uintptr_t *place)
{
	struct USER_BACKING64 *backing;
	int status = mutex64_lock(&file->mutex);

	if (status != 0) { return -5; }
	status = file_map_lock64();
	if (status == 0) {
		status = file_map_open64(file, offset + size, &backing);
		if (status == 0) {
			status = place64(memory, address, backing, offset, size, permissions, kind, place);
		}
		file_map_unlock64();
	}
	(void) mutex64_unlock(&file->mutex);
	return status;
}

/* A private mapping is a copy of what the file holds now. */
static int load64(struct PROCESS64_FILE *file, struct USER_BACKING64 *backing, uint64_t offset)
{
	uint8_t *bytes = (uint8_t *) backing->kernel_address;
	int64_t moved = 1;

	for (size_t done = 0; done < backing->size && moved > 0; done += (size_t) moved) {
		moved = process_file_pread64(file, bytes + done, backing->size - done,
			(int64_t) (offset + done));
		if (moved < 0) { return (int) moved; }
	}
	return user_backing_sync_code64(backing, 0, backing->size);
}

static int file_check64(struct PROCESS64_FILE *file, uint64_t offset, uint64_t size,
	uint64_t protection, uint64_t flags)
{
	const unsigned int access = PROCESS_FILE_READ64 |
		((flags & UNIX64_MAP_SHARED) && (protection & UNIX64_PROT_WRITE) ? PROCESS_FILE_WRITE64 : 0);
	struct FILE_INFO64 info;
	int status;

	if (!file_map_regular64(file->shared)) { return -19; }
	if ((file->shared->flags & access) != access) { return -13; }
	if (offset % USER_PAGE_SIZE64 != 0) { return -22; }
	if (offset > INT64_MAX - size) { return -75; }
	status = process_file_stat64(file, &info);
	if (status != 0) { return status; }
	/* Whole pages beyond the end would have nothing to show. */
	return offset + size > ((uint64_t) info.size64 + USER_PAGE_SIZE64 - 1) / USER_PAGE_SIZE64 *
		USER_PAGE_SIZE64 ? -6 : 0;
}

int64_t unix_mmap64(struct PROCESS64 *process, uint64_t address, uint64_t size,
	uint64_t protection, uint64_t flags, uint64_t fd, uint64_t offset)
{
	const uint64_t sharing = flags & (UNIX64_MAP_SHARED | UNIX64_MAP_PRIVATE);
	struct PROCESS_IMAGE64 *memory = process->memory;
	struct PROCESS64_FILE file = {0};
	struct USER_BACKING64 *backing;
	unsigned int permissions, kind = 0;
	uintptr_t place = 0;
	int status;

	if ((sharing != UNIX64_MAP_SHARED && sharing != UNIX64_MAP_PRIVATE) || size == 0 ||
		(flags & ~(sharing | UNIX64_MAP_FIXED | UNIX64_MAP_ANONYMOUS))) { return -22; }
	if (size > UNIX_MAP_END64) { return -12; }
	if (!(flags & UNIX64_MAP_FIXED)) { address -= address % USER_PAGE_SIZE64; }
	status = round_span64(address, &size);
	if (status == 0) { status = permissions64(protection, &permissions); }
	if (status != 0) { return status; }
	if (sharing == UNIX64_MAP_SHARED) { kind |= USER_MAP_SHARED64; }
	if (flags & UNIX64_MAP_FIXED) { kind |= USER_MAP_FIXED64; }
	if (!(flags & UNIX64_MAP_ANONYMOUS)) {
		status = process_file_hold64(process, fd, &file);
		if (status != 0) { return status; }
		status = file_check64(&file, offset, size, protection, flags);
		if (!(file.shared->flags & PROCESS_FILE_WRITE64) && sharing == UNIX64_MAP_SHARED) {
			kind |= USER_MAP_READ_ONLY64;
		}
	}
	if (status == 0 && file.shared != NULL && sharing == UNIX64_MAP_SHARED) {
		status = place_shared64(memory, address, file.shared, offset, size,
			permissions, kind, &place);
	} else if (status == 0) {
		status = address_space_backing64(size, &backing);
		if (status == 0) {
			if (file.shared != NULL) { status = load64(&file, backing, offset); }
			if (status == 0) {
				status = place64(memory, address, backing, 0, size, permissions, kind, &place);
			}
			(void) user_backing_unpin64(backing);
		}
	}
	process_file_close64(&file);
	/* What FIXED replaced, or all of it after a failure. */
	file_map_reclaim64();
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
	file_map_reclaim64();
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

int unix_msync64(struct PROCESS64 *process, uint64_t address, uint64_t size, uint64_t flags)
{
	struct PROCESS_IMAGE64 *memory = process->memory;
	struct USER_BACKING64 *backing;
	size_t offset, length;
	int status = round_span64(address, &size);

	if ((flags & ~(uint64_t) (UNIX64_MS_ASYNC | UNIX64_MS_INVALIDATE | UNIX64_MS_SYNC)) ||
		!(flags & UNIX64_MS_ASYNC) == !(flags & UNIX64_MS_SYNC)) { return -22; }
	while (status == 0 && size != 0) {
		status = file_map_lock64();
		if (status != 0) { break; }
		(void) mutex64_lock(&memory->mm_mutex);
		status = address_space_shared64(memory->space, address, &backing, &offset, &length);
		(void) mutex64_unlock(&memory->mm_mutex);
		if (status == 0) {
			if (length > size) { length = size; }
			/* A file's backing stays while the lock is held, mapped or not. */
			if (backing != NULL) {
				status = file_map_msync64(backing, offset, length, !!(flags & UNIX64_MS_SYNC));
			}
			address += length;
			size -= length;
		}
		file_map_unlock64();
	}
	return status;
}
