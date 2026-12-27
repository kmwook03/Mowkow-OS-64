#include <arch/platform64.h>
#include <console64.h>
#include <file_map64.h>
#include <kstring64.h>
#include <pipe64.h>
#include <process_file64.h>
#include <pty64.h>
#include <socket64.h>
#include <vfs64.h>

static int64_t fat_read64(struct UNIX_FILE64 *file, void *buffer, size_t size);
static int64_t fat_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size);
static int64_t fat_seek64(struct UNIX_FILE64 *file, int64_t offset, int whence);
static int fat_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info);
static int fat_truncate64(struct UNIX_FILE64 *file, int64_t size);
static int fat_sync64(struct UNIX_FILE64 *file);
static int64_t fat_read_at64(struct UNIX_FILE64 *file, void *buffer, size_t size,
	int64_t offset);
static int64_t fat_write_at64(struct UNIX_FILE64 *file, const void *buffer,
	size_t size, int64_t offset);
static const struct PROCESS_FILE_OPS64 fat_ops64 = {
	.read = fat_read64,
	.write = fat_write64,
	.seek = fat_seek64,
	.stat = fat_stat64,
	.truncate = fat_truncate64,
	.sync = fat_sync64,
	.read_at = fat_read_at64,
	.write_at = fat_write_at64,
};

static int64_t console_read64(struct UNIX_FILE64 *file, void *buffer, size_t size);
static int64_t console_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size);
static int console_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info);
/* Each OFD's access bits select the direction. */
static const struct PROCESS_FILE_OPS64 console_ops64 = {
	.read = console_read64,
	.write = console_write64,
	.stat = console_stat64,
};

static int seekable64(const struct UNIX_FILE64 *shared)
{
	return shared->ops != NULL && shared->ops->seek != NULL;
}

static struct UNIX_FILE64 open_files64[PROCESS_FILE_POOL64];

/* Caller holds irq-save. A reserved reference prevents reuse during open. */
static struct UNIX_FILE64 *allocate_file64(unsigned int access)
{
	for (size_t i = 0; i < sizeof(open_files64) / sizeof(open_files64[0]); i++) {
		struct UNIX_FILE64 *shared = &open_files64[i];

		if (shared->references != 0) { continue; }
		memset(shared, 0, sizeof(*shared));
		shared->references = 1;
		shared->flags = access;
		shared->ops = &fat_ops64;
		return shared;
	}
	return NULL;
}

/* Caller holds irq-save through reference acquisition and FD publication. */
static int retain_file64(struct PROCESS64_FILE *file, struct UNIX_FILE64 **result)
{
	struct UNIX_FILE64 *shared = file->shared;

	if (shared == NULL) { return -9; }
	if (shared->references == ~0U) { return -75; }
	shared->references++;
	*result = shared;
	return 0;
}

/* Caller holds irq-save. MAX_FILES when the table is full. */
static int free_slot64(const struct PROCESS64 *process, int first)
{
	while (first < PROCESS64_MAX_FILES &&
		(process->files[first].used || process->files[first].reserved)) { first++; }
	return first;
}

int process_file_hold64(struct PROCESS64 *process, uint64_t fd, struct PROCESS64_FILE *held)
{
	uint64_t irq = platform_irq_save64();
	int status = -9;

	if (fd < PROCESS64_MAX_FILES && process->files[fd].used) {
		status = retain_file64(&process->files[fd], &held->shared);
		if (status == 0) { *held = process->files[fd]; }
	}
	platform_irq_restore64(irq);
	return status;
}

struct VFS_NODE64 *process_file_cwd64(struct PROCESS64 *process)
{
	uint64_t irq = platform_irq_save64();
	struct VFS_NODE64 *cwd = process->cwd;

	if (cwd != NULL) { vfs_node_get64(cwd); }
	platform_irq_restore64(irq);
	return cwd;
}

static int open_file64(struct PROCESS64 *process, const char *name,
	unsigned int flags, unsigned int access, int cloexec, int first, int *newfd,
	int (*open_backend)(struct VFS_NODE64 *, struct UNIX_FILE64 *, const char *,
		unsigned int))
{
	if (process == NULL || name == NULL || newfd == NULL ||
		(cloexec != 0 && cloexec != 1)) { return -22; }
	uint64_t irq = platform_irq_save64();
	struct VFS_NODE64 *cwd;
	int fd = free_slot64(process, first);

	if (fd == PROCESS64_MAX_FILES) {
		platform_irq_restore64(irq);
		return -24;
	}
	struct PROCESS64_FILE prepared = {.cloexec = cloexec, .shared = allocate_file64(access)};

	process->files[fd].reserved = prepared.shared != NULL;
	platform_irq_restore64(irq);
	if (prepared.shared == NULL) { return -23; }
	/* Keep the FD unpublished until the sleeping backend succeeds; no
	 * allocation may fail after file mutation.
	 */
	cwd = process_file_cwd64(process);
	/* Mappings of the file lose what truncation cuts in the same step. */
	int truncate = flags & FILE_TRUNCATE64;
	int status = truncate ? file_map_lock64() : 0;

	if (status == 0) {
		status = open_backend(cwd, prepared.shared, name, flags);
		if (truncate && status == 0 && file_map_regular64(prepared.shared)) {
			struct FILE_MAP64 *map;

			status = file_map_find64(prepared.shared, &map);
			file_map_resize64(map, 0);
		}
		if (truncate) { file_map_unlock64(); }
	}
	if (cwd != NULL) { vfs_node_put64(cwd); }
	if (status != 0) { process_file_close64(&prepared); }
	prepared.used = status == 0;
	irq = platform_irq_save64();
	process->files[fd] = prepared;
	if (status == 0) { *newfd = fd; }
	platform_irq_restore64(irq);
	return status;
}

static int open_checked64(struct PROCESS64 *process, const char *name,
	unsigned int flags, unsigned int mode, int cloexec, int *newfd,
	int (*open_backend)(struct VFS_NODE64 *, struct UNIX_FILE64 *, const char *,
		unsigned int))
{
	unsigned int access = mode & (PROCESS_FILE_READ64 | PROCESS_FILE_WRITE64);

	if (access == 0 || (mode & ~(access | PROCESS_FILE_APPEND64)) ||
		!(flags & FILE_WRITING64) != !(access & PROCESS_FILE_WRITE64)) { return -22; }
	return open_file64(process, name, flags, mode, cloexec, 0, newfd, open_backend);
}

/* Bare FAT-root names ignore the working directory. */
static int fat_open_backend64(struct VFS_NODE64 *cwd, struct UNIX_FILE64 *file,
	const char *name, unsigned int flags)
{
	(void) cwd;
	return fd64_open_checked(&file->handle, name, flags);
}

int process_file_open64(struct PROCESS64 *process, const char *name,
	unsigned int flags, unsigned int mode, int cloexec, int *newfd)
{
	return open_checked64(process, name, flags, mode, cloexec, newfd, fat_open_backend64);
}

int process_file_open_path64(struct PROCESS64 *process, const char *path,
	unsigned int flags, unsigned int mode, int cloexec, int *newfd)
{
	return open_checked64(process, path, flags, mode, cloexec, newfd, vfs_open_path64);
}

int process_file_open_private64(struct PROCESS64 *process, struct UNIX_FILE64 *file,
	const char *path, unsigned int flags)
{
	if (process == NULL || path == NULL) { return -22; }
	*file = (struct UNIX_FILE64) {
		.references = 1, .ops = &fat_ops64,
		.flags = flags & FILE_WRITING64 ? PROCESS_FILE_WRITE64 : PROCESS_FILE_READ64,
	};
	struct VFS_NODE64 *cwd = process_file_cwd64(process);
	int status = vfs_open_path64(cwd, file, path, flags);

	if (cwd != NULL) { vfs_node_put64(cwd); }
	return status;
}

void process_file_close_private64(struct UNIX_FILE64 *file)
{
	if (file->node != NULL) { vfs_node_put64(file->node); }
	file->node = NULL;
}

/* Regular files take the lock of the mappings around each operation. */
static int map_lock64(struct UNIX_FILE64 *file, struct FILE_MAP64 **map)
{
	int status;

	*map = NULL;
	if (!file_map_regular64(file)) { return 0; }
	status = file_map_lock64();
	if (status != 0) { return status; }
	status = file_map_find64(file, map);
	if (status != 0) { file_map_unlock64(); }
	return status;
}

static void map_unlock64(const struct UNIX_FILE64 *file)
{
	if (file_map_regular64(file)) { file_map_unlock64(); }
}

static int resize64(struct UNIX_FILE64 *file, int64_t size)
{
	struct FILE_MAP64 *map;
	int status;

	if (file->ops == NULL || file->ops->truncate == NULL) { return -22; }
	status = map_lock64(file, &map);
	if (status != 0) { return status; }
	status = file->ops->truncate(file, size);
	if (status == 0) { file_map_resize64(map, (uint64_t) size); }
	map_unlock64(file);
	return status;
}

int process_file_truncate_path64(struct PROCESS64 *process, const char *path,
	int64_t size)
{
	struct UNIX_FILE64 file;
	int status = process_file_open_private64(process, &file, path, FILE_WRITING64);

	if (status != 0) { return status; }
	status = resize64(&file, size);
	process_file_close_private64(&file);
	return status;
}

static int legacy_open_backend64(struct VFS_NODE64 *cwd, struct UNIX_FILE64 *file,
	const char *name, unsigned int flags)
{
	struct FDHANDLE64 *handle = &file->handle;

	(void) cwd;
	/* Preserve legacy create fallback and truncate-only-for-existing behavior. */
	if (fd64_open(handle, name) == 0) {
		if (!(flags & FILE_CREATE64) || fd64_create(handle, name) == 0) { return -5; }
	} else if ((flags & FILE_TRUNCATE64) && fd64_truncate(handle, 0) != 0) {
		return -5;
	}
	return 0;
}

int process_file_open_legacy64(struct PROCESS64 *process, const char *name,
	unsigned int flags, int *newfd)
{
	if (flags & ~(unsigned int) (FILE_CREATE64 | FILE_TRUNCATE64)) { return -22; }
	return open_file64(process, name, flags,
		PROCESS_FILE_READ64 | PROCESS_FILE_WRITE64, 0, 3, newfd, legacy_open_backend64);
}

static int duplicate_file64(struct PROCESS64_FILE *source,
	struct PROCESS64_FILE *target, int cloexec)
{
	struct UNIX_FILE64 *shared;
	int status = retain_file64(source, &shared);

	if (status != 0) { return status; }
	/* Acquire before dropping target: both descriptors may name one OFD. */
	process_file_close64(target);
	*target = *source;
	target->shared = shared;
	target->cloexec = cloexec;
	return 0;
}

int process_file_dup64(struct PROCESS64 *process, int oldfd, int minimum,
	int cloexec, int *newfd)
{
	if (process == NULL || newfd == NULL || minimum < 0 ||
		minimum >= PROCESS64_MAX_FILES || (cloexec != 0 && cloexec != 1)) { return -22; }
	uint64_t irq = platform_irq_save64();
	int status = -9;

	if (oldfd < 0 || oldfd >= PROCESS64_MAX_FILES || !process->files[oldfd].used) {
		goto out;
	}
	int fd = free_slot64(process, minimum);

	status = fd == PROCESS64_MAX_FILES ? -24 :
		duplicate_file64(&process->files[oldfd], &process->files[fd], cloexec);
	if (status == 0) { *newfd = fd; }
out:
	platform_irq_restore64(irq);
	return status;
}

int process_file_dup264(struct PROCESS64 *process, int oldfd, int newfd)
{
	if (process == NULL) { return -22; }
	if (oldfd < 0 || oldfd >= PROCESS64_MAX_FILES ||
		newfd < 0 || newfd >= PROCESS64_MAX_FILES) { return -9; }
	uint64_t irq = platform_irq_save64();
	int status = -9;

	if (process->files[oldfd].used) {
		status = oldfd == newfd ? 0 : process->files[newfd].reserved ? -16 :
			duplicate_file64(&process->files[oldfd], &process->files[newfd], 0);
	}
	platform_irq_restore64(irq);
	return status;
}

int process_file_pipe64(struct PROCESS64 *process, unsigned int flags, int cloexec,
	int fds[2])
{
	struct UNIX_FILE64 *ends[2];
	uint64_t irq = platform_irq_save64();
	int slots[2], status = -23;

	slots[0] = free_slot64(process, 0);
	slots[1] = free_slot64(process, slots[0] + 1);
	if (slots[1] >= PROCESS64_MAX_FILES) {
		platform_irq_restore64(irq);
		return -24;
	}
	ends[0] = allocate_file64(PROCESS_FILE_READ64 | flags);
	ends[1] = allocate_file64(PROCESS_FILE_WRITE64 | flags);
	if (ends[0] != NULL && ends[1] != NULL) { status = pipe64_create(ends[0], ends[1]); }
	for (int i = 0; i < 2; i++) {
		if (status == 0) {
			process->files[slots[i]] = (struct PROCESS64_FILE) {
				.used = 1, .cloexec = cloexec, .shared = ends[i]
			};
			fds[i] = slots[i];
		} else if (ends[i] != NULL) {
			ends[i]->references = 0;
		}
	}
	platform_irq_restore64(irq);
	return status;
}

int process_file_socket64(struct PROCESS64 *process, struct SOCKET64 *socket,
	unsigned int flags, int cloexec, int *newfd)
{
	int fd = free_slot64(process, 0);
	struct UNIX_FILE64 *file;

	if (fd == PROCESS64_MAX_FILES) { return -24; }
	file = allocate_file64(PROCESS_FILE_READ64 | PROCESS_FILE_WRITE64 | flags);
	if (file == NULL) { return -23; }
	file->ops = &socket64_ops;
	file->socket = socket;
	process->files[fd] = (struct PROCESS64_FILE) {
		.used = 1, .cloexec = cloexec, .shared = file
	};
	*newfd = fd;
	return 0;
}

int process_file_get_cloexec64(struct PROCESS64 *process, int fd, int *cloexec)
{
	if (process == NULL || cloexec == NULL) { return -22; }
	if (fd < 0 || fd >= PROCESS64_MAX_FILES) { return -9; }
	uint64_t irq = platform_irq_save64();
	int status = -9;

	if (process->files[fd].used) {
		*cloexec = process->files[fd].cloexec;
		status = 0;
	}
	platform_irq_restore64(irq);
	return status;
}

int process_file_set_cloexec64(struct PROCESS64 *process, int fd, int cloexec)
{
	if (process == NULL || (cloexec != 0 && cloexec != 1)) { return -22; }
	if (fd < 0 || fd >= PROCESS64_MAX_FILES) { return -9; }
	uint64_t irq = platform_irq_save64();
	int status = -9;

	if (process->files[fd].used) {
		process->files[fd].cloexec = cloexec;
		status = 0;
	}
	platform_irq_restore64(irq);
	return status;
}

int process_file_get_status64(struct PROCESS64 *process, int fd, unsigned int *flags)
{
	if (process == NULL || flags == NULL) { return -22; }
	if (fd < 0 || fd >= PROCESS64_MAX_FILES) { return -9; }
	uint64_t irq = platform_irq_save64();
	struct UNIX_FILE64 *shared = process->files[fd].used ? process->files[fd].shared : NULL;

	if (shared != NULL) { *flags = shared->flags; }
	platform_irq_restore64(irq);
	return shared != NULL ? 0 : -9;
}

int process_file_set_status64(struct PROCESS64 *process, int fd, unsigned int flags)
{
	if (process == NULL || (flags & ~PROCESS_FILE_STATUS64)) { return -22; }
	if (fd < 0 || fd >= PROCESS64_MAX_FILES) { return -9; }
	uint64_t irq = platform_irq_save64();
	struct UNIX_FILE64 *shared = process->files[fd].used ? process->files[fd].shared : NULL;
	int status = -9;

	if (shared != NULL) {
		shared->flags = (shared->flags & ~PROCESS_FILE_STATUS64) | flags;
		status = 0;
	}
	platform_irq_restore64(irq);
	return status;
}

int process_file_inherit64(struct PROCESS64 *parent, struct PROCESS64 *child)
{
	uint64_t irq = platform_irq_save64();
	int status = 0;

	child->cwd = process_file_cwd64(parent);
	memcpy(child->cwd_path, parent->cwd_path, sizeof(child->cwd_path));

	for (size_t i = 0; i < PROCESS64_MAX_FILES; i++) {
		if (!parent->files[i].used) { continue; }
		struct UNIX_FILE64 *shared;

		status = retain_file64(&parent->files[i], &shared);
		if (status != 0) { break; }
		child->files[i] = parent->files[i];
	}
	platform_irq_restore64(irq);
	if (status != 0) { process_files_close64(child, 0); }
	return status;
}

void process_file_close64(struct PROCESS64_FILE *file)
{
	uint64_t irq = platform_irq_save64();
	struct UNIX_FILE64 *shared = file->shared;

	/* Neither release ever sleeps, so irq-save may cover them. */
	if (shared != NULL && --shared->references == 0) {
		if (shared->ops != NULL && shared->ops->release != NULL) {
			shared->ops->release(shared);
		}
		if (shared->node != NULL) { vfs_node_put64(shared->node); }
		shared->node = NULL;
	}
	memset(file, 0, sizeof(*file));
	platform_irq_restore64(irq);
}

int process_fd_close64(struct PROCESS64 *process, int fd)
{
	if (process == NULL) { return -22; }
	if (fd < 0 || fd >= PROCESS64_MAX_FILES) { return -9; }
	uint64_t irq = platform_irq_save64();
	int status = -9;

	if (process->files[fd].used) {
		process_file_close64(&process->files[fd]);
		status = 0;
	}
	platform_irq_restore64(irq);
	return status;
}

void process_files_close64(struct PROCESS64 *process, int cloexec_only)
{
	uint64_t irq = platform_irq_save64();

	for (size_t i = 0; i < PROCESS64_MAX_FILES; i++) {
		if (!cloexec_only || process->files[i].cloexec) {
			process_file_close64(&process->files[i]);
		}
	}
	platform_irq_restore64(irq);
	/* exec keeps the working directory; every other close drops it. */
	if (!cloexec_only && process->cwd != NULL) {
		vfs_node_put64(process->cwd);
		process->cwd = NULL;
		process->cwd_path[0] = '\0';
	}
}

static int64_t fat_read64(struct UNIX_FILE64 *file, void *buffer, size_t size)
{
	return fd64_read_checked(&file->handle, buffer, size);
}

static int64_t fat_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size)
{
	return fd64_write_checked(&file->handle, buffer, size);
}

static int64_t fat_seek64(struct UNIX_FILE64 *file, int64_t offset, int whence)
{
	return fd64_seek_checked(&file->handle, offset, whence);
}

static int fat_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info)
{
	return fd64_stat_checked(&file->handle, NULL, info);
}

static int fat_truncate64(struct UNIX_FILE64 *file, int64_t size)
{
	return fd64_truncate_checked(&file->handle, size);
}

static int fat_sync64(struct UNIX_FILE64 *file)
{
	return fd64_fsync_checked(&file->handle);
}

/* A handle copy carries the I/O, so the shared cursor never moves. Seeking
 * beyond EOF is ENOTSUP (no holes): a read there is EOF, a write fails.
 */
static int64_t fat_read_at64(struct UNIX_FILE64 *file, void *buffer, size_t size,
	int64_t offset)
{
	struct FDHANDLE64 local = file->handle;
	int64_t result = fd64_seek_checked(&local, offset, 0);

	if (result == -95) { return 0; }
	return result < 0 ? result : fd64_read_checked(&local, buffer, size);
}

static int64_t fat_write_at64(struct UNIX_FILE64 *file, const void *buffer,
	size_t size, int64_t offset)
{
	struct FDHANDLE64 local = file->handle;
	int64_t result = fd64_seek_checked(&local, offset, 0);

	return result < 0 ? result : fd64_write_checked(&local, buffer, size);
}

static int64_t console_read64(struct UNIX_FILE64 *file, void *buffer, size_t size)
{
	int64_t count = (int64_t) console64_read_con(file->console, buffer, size);

	return count < 0 ? -4 : count;
}

static int64_t console_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size)
{
	console64_write_con(file->console, buffer, size);
	return (int64_t) size;
}

/* Stdio has no node; it is the terminal /dev/tty names. */
static int console_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info)
{
	*info = (struct FILE_INFO64) {
		.identity64 = file->node != NULL ? file->node->identity : VFS_TTY_IDENTITY64,
		.flags64 = FILE_DEVICE64,
	};
	return 0;
}

int process_file_console64(struct UNIX_FILE64 *file)
{
	struct TTY64 *tty = tty64_controlling();

	if (tty == NULL) { return -6; }
	tty64_stream(file, tty);
	return 0;
}

int process_file_stdio64(struct PROCESS64 *process, struct CONSOLE64 *console)
{
	if (process == NULL || console == NULL) { return -22; }
	uint64_t irq = platform_irq_save64();
	struct UNIX_FILE64 *input = allocate_file64(PROCESS_FILE_READ64);
	struct UNIX_FILE64 *output = allocate_file64(PROCESS_FILE_WRITE64);
	int status = -23;

	if (input != NULL && output != NULL) {
		input->ops = output->ops = &console_ops64;
		input->console = output->console = console;
		output->references = 2;
		process->files[0] = (struct PROCESS64_FILE) {.used = 1, .shared = input};
		process->files[1] = (struct PROCESS64_FILE) {.used = 1, .shared = output};
		process->files[2] = process->files[1];
		status = 0;
	} else {
		if (input != NULL) { input->references = 0; }
		if (output != NULL) { output->references = 0; }
	}
	platform_irq_restore64(irq);
	return status;
}

void process_file_set_terminal64(struct PROCESS64 *process, struct TTY64 *tty)
{
	for (size_t i = 0; i < PROCESS64_MAX_FILES; i++) {
		struct UNIX_FILE64 *shared = process->files[i].shared;

		/* Once for all descriptors of an OFD: they see the new kind. */
		if (!process->files[i].used || shared->ops != &console_ops64) { continue; }
		tty->references++;
		tty64_stream(shared, tty);
	}
}

int process_file_tty64(const struct PROCESS64_FILE *file)
{
	uint64_t irq = platform_irq_save64();
	const struct UNIX_FILE64 *shared = file != NULL && file->used ? file->shared : NULL;
	int tty = shared != NULL &&
		(shared->ops == &console_ops64 || process_file_terminal64(file) != NULL);

	platform_irq_restore64(irq);
	return tty;
}

struct TTY64 *process_file_terminal64(const struct PROCESS64_FILE *file)
{
	return file->used && (file->shared->ops == &tty_ops64 || file->shared->ops == &pty_ops64) ?
		file->shared->tty : NULL;
}

/* Access bits are immutable, so callers may test them without irq-save. */
static int can_access64(const struct UNIX_FILE64 *shared, int writing)
{
	if (shared->ops == NULL) { return 0; }
	return writing ? (shared->flags & PROCESS_FILE_WRITE64) && shared->ops->write :
		(shared->flags & PROCESS_FILE_READ64) && shared->ops->read;
}

int process_file_check64(const struct PROCESS64_FILE *file, int writing)
{
	uint64_t irq = platform_irq_save64();
	const struct UNIX_FILE64 *shared = file != NULL && file->used ? file->shared : NULL;
	int open = shared != NULL && can_access64(shared, writing);

	platform_irq_restore64(irq);
	return open ? 0 : -9;
}

/* Only seekable OFDs take the cursor mutex; streams synchronize internally. */
static int lock_file64(struct PROCESS64_FILE *file)
{
	if (file == NULL || !file->used || file->shared == NULL) { return -9; }
	return seekable64(file->shared) ? mutex64_lock(&file->shared->mutex) : 0;
}

static void process_file_unlock64(struct PROCESS64_FILE *file)
{
	if (file->shared != NULL && seekable64(file->shared)) {
		(void) mutex64_unlock(&file->shared->mutex);
	}
}

/* At `offset`, else at the cursor. Mappings of the file take part. */
static int64_t transfer64(struct UNIX_FILE64 *file, void *input, const void *output,
	size_t size, const int64_t *offset)
{
	struct FILE_MAP64 *map;
	int64_t result = map_lock64(file, &map), start;

	if (result != 0) { return result; }
	if (offset != NULL) {
		result = input != NULL ? file->ops->read_at(file, input, size, *offset) :
			file->ops->write_at(file, output, size, *offset);
	} else {
		result = input != NULL ? file->ops->read(file, input, size) :
			file->ops->write(file, output, size);
	}
	if (map != NULL && result > 0) {
		start = offset != NULL ? *offset : file->ops->seek(file, 0, 1) - result;
		if (start < 0) { result = -5; }
		else if (input != NULL) { file_map_read64(map, input, (size_t) result, (uint64_t) start); }
		else { file_map_write64(map, output, (size_t) result, (uint64_t) start); }
	}
	map_unlock64(file);
	return result;
}

int64_t process_file_read64(struct PROCESS64_FILE *file, void *buffer, size_t size)
{
	if (file == NULL) { return -9; }
	if (buffer == NULL || size > INT64_MAX) { return -22; }
	int status = lock_file64(file);

	if (status != 0) { return status; }
	struct UNIX_FILE64 *shared = file->shared;
	int64_t result = can_access64(shared, 0) ? transfer64(shared, buffer, NULL, size, NULL) : -9;

	process_file_unlock64(file);
	return result;
}

int64_t process_file_write64(struct PROCESS64_FILE *file, const void *buffer,
	size_t size)
{
	if (file == NULL) { return -9; }
	if (buffer == NULL || size > INT64_MAX) { return -22; }
	int status = lock_file64(file);

	if (status != 0) { return status; }
	struct UNIX_FILE64 *shared = file->shared;
	int64_t result = can_access64(shared, 1) ? 0 : -9;

	if (result == 0 && (shared->flags & PROCESS_FILE_APPEND64) && seekable64(shared)) {
		result = shared->ops->seek(shared, 0, 2);
	}
	if (result >= 0) { result = transfer64(shared, NULL, buffer, size, NULL); }

	process_file_unlock64(file);
	return result;
}

int64_t process_file_seek64(struct PROCESS64_FILE *file, int64_t offset, int whence)
{
	if (file == NULL) { return -9; }
	if (whence < 0 || whence > 2) { return -22; }
	int status = lock_file64(file);

	if (status != 0) { return status; }
	struct UNIX_FILE64 *shared = file->shared;
	int64_t result = shared->ops && shared->ops->seek ?
		shared->ops->seek(shared, offset, whence) : -29;

	process_file_unlock64(file);
	return result;
}

int process_file_stat64(struct PROCESS64_FILE *file, struct FILE_INFO64 *info)
{
	struct FILE_INFO64 snapshot = {0};

	if (info == NULL) { return -22; }
	int status = lock_file64(file);

	if (status != 0) { return status; }
	struct UNIX_FILE64 *shared = file->shared;

	status = shared->ops && shared->ops->stat ? shared->ops->stat(shared, &snapshot) : -95;
	process_file_unlock64(file);
	if (status == 0) { *info = snapshot; }
	return status;
}

int process_file_truncate64(struct PROCESS64_FILE *file, int64_t size)
{
	int status = lock_file64(file);

	if (status != 0) { return status; }
	struct UNIX_FILE64 *shared = file->shared;

	status = !(shared->flags & PROCESS_FILE_WRITE64) ? -9 : resize64(shared, size);
	process_file_unlock64(file);
	return status;
}

int process_file_sync64(struct PROCESS64_FILE *file)
{
	int status = lock_file64(file);

	if (status != 0) { return status; }
	struct UNIX_FILE64 *shared = file->shared;

	struct FILE_MAP64 *map;

	status = shared->ops && shared->ops->sync ? map_lock64(shared, &map) : -22;
	if (status == 0) {
		status = file_map_sync64(map);
		if (status == 0) { status = shared->ops->sync(shared); }
		map_unlock64(shared);
	}
	process_file_unlock64(file);
	return status;
}

static int64_t positional64(struct PROCESS64_FILE *file, void *read_buffer,
	const void *write_buffer, size_t size, int64_t offset)
{
	int writing = write_buffer != NULL;

	if (file == NULL) { return -9; }
	if ((!writing && read_buffer == NULL) || size > INT64_MAX || offset < 0) {
		return -22;
	}
	int64_t result = lock_file64(file);

	if (result != 0) { return result; }
	struct UNIX_FILE64 *shared = file->shared;

	if (!can_access64(shared, writing)) {
		result = -9;
	} else if (writing && (shared->flags & PROCESS_FILE_APPEND64)) {
		result = -95;
	} else if (writing ? shared->ops->write_at == NULL : shared->ops->read_at == NULL) {
		result = -29;
	} else {
		result = transfer64(shared, read_buffer, write_buffer, size, &offset);
	}
	process_file_unlock64(file);
	return result;
}

int64_t process_file_pread64(struct PROCESS64_FILE *file, void *buffer, size_t size,
	int64_t offset)
{
	return positional64(file, buffer, NULL, size, offset);
}

int64_t process_file_pwrite64(struct PROCESS64_FILE *file, const void *buffer,
	size_t size, int64_t offset)
{
	if (buffer == NULL) { return file == NULL ? -9 : -22; }
	return positional64(file, NULL, buffer, size, offset);
}
