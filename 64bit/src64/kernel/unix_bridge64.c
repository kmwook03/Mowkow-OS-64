/* UNIX v1 syscall dispatcher and checked file operations. */
#include <console64.h>
#include <memory64.h>
#include <mtask64.h>
#include <shutdown64.h>
#include <arch/platform64.h>
#include <kstring64.h>
#include <signal64.h>
#include <process64.h>
#include <process_file64.h>
#include <socket64.h>
#include <syscall64.h>
#include <tty64.h>
#include <uapi/unix64.h>
#include <unix_mmap64.h>
#include <unix_wait64.h>
#include <user_access64.h>
#include <vfs64.h>

_Static_assert(UNIX_HEAP_SIZE64 / USER_PAGE_SIZE64 < UINT16_MAX,
	"arena allocation lengths must not alias tail markers");

static int valid_fd64(const struct PROCESS64 *process, uint64_t fd)
{
	return fd < PROCESS64_MAX_FILES && process->files[fd].used;
}

/* offset is NULL for cursor I/O, else the positional PREAD/PWRITE offset. */
static int64_t unix_io64(struct PROCESS64_FILE *file,
	void *buffer, uint64_t size, int writing, const int64_t *offset)
{
	struct USER_ACCESS64 access = {0};
	void *snapshot;
	int64_t result;

	if (!writing && file->shared->ops->readdir != NULL) { return -21; }
	result = process_file_check64(file, writing);
	if (result != 0) { return result; }
	if (size > INT64_MAX || (offset != NULL && *offset < 0)) { return -22; }
	if (size == 0) { return 0; }
	if (writing ? !process64_user_range_valid(buffer, size) :
		!process64_user_write_valid(buffer, size)) { return -14; }
	snapshot = process64_io_buffer(size);
	if (snapshot == NULL) { return -12; }
	if (writing) {
		if (copy_from_user64(snapshot, buffer, size) != 0) { return -14; }
		return offset != NULL ? process_file_pwrite64(file, snapshot, size, *offset) :
			process_file_write64(file, snapshot, size);
	}
	result = user_access_begin64(&access, buffer, size, USER_WRITE64);
	if (result != 0) { return result; }
	result = offset != NULL ? process_file_pread64(file, snapshot, size, *offset) :
		process_file_read64(file, snapshot, size);
	if (result >= 0) {
		if ((uint64_t) result > size) { result = -5; }
		else if (copy_to_user_access64(&access, snapshot, result) != 0) { result = -14; }
	}
	user_access_end64(&access);
	return result;
}

/* FAT date/time carries no zone; read it as UTC. Absent or invalid fields
 * yield 0; an impossible day such as Feb 31 normalizes into the next month.
 */
static int64_t unix_fat_time64(uint16_t date, uint16_t time)
{
	int64_t year = 1980 + (date >> 9), month = (date >> 5) & 15, day = date & 31;
	int64_t hour = time >> 11, minute = (time >> 5) & 63, second = (time & 31) * 2;

	if (month < 1 || month > 12 || day < 1 || hour > 23 || minute > 59 || second > 59) {
		return 0;
	}
	/* Civil date to days since 1970-01-01, with March-based years. */
	year -= month <= 2;
	int64_t era = year / 400, of_era = year - era * 400;
	int64_t of_year = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
	int64_t days = era * 146097 + of_era * 365 + of_era / 4 - of_era / 100 + of_year - 719468;

	return days * 86400 + hour * 3600 + minute * 60 + second;
}

static void unix_stat_fill64(struct UNIX_STAT64 *wire, const struct FILE_INFO64 *info,
	const struct VFS_ATTR64 *attr)
{
	int64_t time = unix_fat_time64(info->date64, info->time64);

	memset(wire, 0, sizeof(*wire));
	wire->device = 1;
	/* FAT's root is identity 0; every other one is unique across mounts, so
	 * one device number suffices.
	 */
	wire->inode = info->identity64 != 0 ? info->identity64 : 1;
	wire->links = 1;
	wire->size = info->size64;
	wire->blocks = ((int64_t) info->size64 + 511) / 512;
	wire->mode = info->flags64 & FILE_DIRECTORY64 ? UNIX64_S_IFDIR | 0755 :
		info->flags64 & FILE_DEVICE64 ? UNIX64_S_IFCHR | 0666 :
		info->flags64 & FILE_PIPE64 ? UNIX64_S_IFIFO | 0600 :
		info->flags64 & FILE_SOCKET64 ? UNIX64_S_IFSOCK | 0777 : UNIX64_S_IFREG | 0755;
	if (info->flags64 & FILE_DEVICE64) { wire->special_device = wire->inode; }
	wire->access_time.seconds = wire->modify_time.seconds =
		wire->change_time.seconds = time;
	if (attr->mode != 0) {
		wire->mode = attr->mode;
		wire->uid = attr->uid;
		wire->gid = attr->gid;
		wire->links = attr->links;
		wire->access_time.seconds = attr->accessed;
		wire->modify_time.seconds = attr->modified;
		wire->change_time.seconds = attr->changed;
	}
	if (info->flags64 & FILE_READONLY64) { wire->mode &= ~0222U; }
	wire->block_size = 512;
}

/* FSTAT of `file`, or STAT of `path` if that is NULL. The output lease spans
 * backend work and copyout.
 */
static int64_t unix_stat64(struct PROCESS64 *process, struct PROCESS64_FILE *file,
	const char *path, void *buffer)
{
	struct VFS_NODE64 *cwd = NULL;
	struct USER_ACCESS64 access = {0};
	struct FILE_INFO64 info;
	struct VFS_ATTR64 attr;
	struct UNIX_STAT64 wire;
	char name[VFS_PATH_MAX64];
	int64_t status;

	if (file == NULL) {
		status = copy_string_from_user64(name, sizeof(name), path);
		if (status < 0) { return status; }
		if (status == 0) { return -2; }
		cwd = process_file_cwd64(process);
	}
	status = user_access_begin64(&access, buffer, sizeof(wire), USER_WRITE64);
	if (status != 0) { goto out; }
	status = file == NULL ? vfs_stat_path64(cwd, name, &info, &attr) :
		process_file_stat64(file, &info);
	if (status == 0 && file != NULL) {
		struct VFS_NODE64 *node = file->shared->node;

		attr.mode = 0;
		if (node != NULL && node->ops->attr != NULL) { status = node->ops->attr(node, &attr); }
	}
	if (status == 0) {
		unix_stat_fill64(&wire, &info, &attr);
		status = copy_to_user_access64(&access, &wire, sizeof(wire));
	}
	user_access_end64(&access);
out:
	if (cwd != NULL) { vfs_node_put64(cwd); }
	return status;
}

/* CHMOD and CHOWN of `path`, or of `file` if that is not NULL. */
static int64_t unix_change_attr64(struct PROCESS64 *process, struct PROCESS64_FILE *file,
	const char *path, uint64_t mode, uint64_t uid, uint64_t gid)
{
	char name[VFS_PATH_MAX64];
	int64_t status;

	if (mode != VFS_KEEP64 && (mode & ~(uint64_t) 07777)) { return -22; }
	if ((uid | gid) > UINT32_MAX) { return -22; }
	if (file != NULL) {
		return file->shared->node == NULL ? -95 : vfs_change_attr64(file->shared->node,
			(uint32_t) mode, (uint32_t) uid, (uint32_t) gid);
	}
	status = copy_string_from_user64(name, sizeof(name), path);
	if (status < 0) { return status; }
	if (status == 0) { return -2; }
	struct VFS_NODE64 *cwd = process_file_cwd64(process);

	status = vfs_change_attr_path64(cwd, name, (uint32_t) mode, (uint32_t) uid, (uint32_t) gid);
	if (cwd != NULL) { vfs_node_put64(cwd); }
	return status;
}

static int64_t unix_access64(struct PROCESS64 *process, const char *path, uint64_t mode)
{
	char name[VFS_PATH_MAX64];
	struct FILE_INFO64 info;
	struct VFS_ATTR64 attr;
	int64_t status;

	if (mode & ~(uint64_t) (UNIX64_ACCESS_EFFECTIVE | 7)) { return -22; }
	status = copy_string_from_user64(name, sizeof(name), path);
	if (status < 0) { return status; }
	if (status == 0) { return -2; }
	if (!(mode & UNIX64_ACCESS_EFFECTIVE)) { credentials64_use_real64(); }
	struct VFS_NODE64 *cwd = process_file_cwd64(process);

	status = vfs_stat_path64(cwd, name, &info, &attr);
	if (cwd != NULL) { vfs_node_put64(cwd); }
	if (status != 0) { return status; }
	if ((mode & UNIX64_ACCESS_WRITE) && (info.flags64 & FILE_VOLUME_READONLY64)) { return -30; }
	if (attr.mode == 0) {
		/* Root's, as FAT opens it. */
		attr = (struct VFS_ATTR64) {
			.mode = 0755 | (info.flags64 & FILE_DIRECTORY64 ? UNIX64_S_IFDIR : UNIX64_S_IFREG),
		};
	}
	return vfs_permit64(&attr, (unsigned int) mode & 7);
}

static int64_t unix_umask64(struct PROCESS64 *process, uint64_t mask)
{
	uint64_t irq = platform_irq_save64();
	uint32_t old = process->umask;

	process->umask = (uint32_t) mask & 0777;
	platform_irq_restore64(irq);
	return old;
}

/* A transient handle owns nothing, so it needs no close. The lookup and the
 * resize take the filesystem mutex separately; a slot reused in between
 * fails the resize's reload (EIO) rather than resizing another file.
 */
static int64_t unix_truncate64(struct PROCESS64 *process, const char *path, int64_t size)
{
	char name[VFS_PATH_MAX64];
	int64_t status = copy_string_from_user64(name, sizeof(name), path);

	if (status < 0) { return status; }
	if (status == 0) { return -2; }
	if (size < 0) { return -22; }
	return process_file_truncate_path64(process, name, size);
}

static int64_t unix_chdir64(struct PROCESS64 *process, const char *path)
{
	char name[VFS_PATH_MAX64];
	int64_t status = copy_string_from_user64(name, sizeof(name), path);

	if (status < 0) { return status; }
	if (status == 0) { return -2; }
	return vfs_chdir64(&process->cwd, process->cwd_path, name);
}

/* `target` is the second path of RENAME and LINK, else unused. */
static int64_t unix_change64(struct PROCESS64 *process, unsigned int op, const char *path,
	const char *target)
{
	char name[VFS_PATH_MAX64];
	char other[VFS_PATH_MAX64];
	int64_t length = copy_string_from_user64(name, sizeof(name), path);
	int two = op == VFS_RENAME64 || op == VFS_LINK64;

	if (length < 0) { return length; }
	if (length == 0) { return -2; }
	/* "dir/" names the directory itself; "/" keeps its slash. */
	if ((op & 0xffff) == VFS_MKDIR64 || op == VFS_RMDIR64) {
		while (length > 1 && name[length - 1] == '/') { name[--length] = '\0'; }
	}
	if (two) {
		length = copy_string_from_user64(other, sizeof(other), target);
		if (length < 0) { return length; }
		if (length == 0) { return -2; }
	}
	struct VFS_NODE64 *cwd = process_file_cwd64(process);
	int status = vfs_change_path64(cwd, op, name, two ? other : NULL);

	if (cwd != NULL) { vfs_node_put64(cwd); }
	return status;
}

static int64_t unix_getcwd64(struct PROCESS64 *process, void *buffer, uint64_t size)
{
	char text[VFS_PATH_MAX64];
	uint64_t irq = platform_irq_save64();
	size_t length;

	memcpy(text, process->cwd_path, sizeof(text));
	platform_irq_restore64(irq);
	if (text[0] == '\0') { memcpy(text, "/", 2); }
	length = strlen(text) + 1;
	if (size < length) { return -34; }
	return copy_to_user64(buffer, text, length) != 0 ? -14 : (int64_t) length;
}

/* Translate internal PROCESS_FILE_* bits to the wire status word. */
static int64_t unix_getfl64(struct PROCESS64 *process, int fd)
{
	unsigned int flags = 0;
	int status = process_file_get_status64(process, fd, &flags);
	unsigned int access = flags & (PROCESS_FILE_READ64 | PROCESS_FILE_WRITE64);

	if (status != 0) { return status; }
	return (access == PROCESS_FILE_WRITE64 ? UNIX64_FL_WRONLY :
		access == PROCESS_FILE_READ64 ? UNIX64_FL_RDONLY : UNIX64_FL_RDWR) |
		(flags & PROCESS_FILE_APPEND64 ? UNIX64_FL_APPEND : 0) |
		(flags & PROCESS_FILE_NONBLOCK64 ? UNIX64_FL_NONBLOCK : 0);
}

static int64_t unix_setfl64(struct PROCESS64 *process, int fd, uint64_t wire)
{
	if (wire & ~(uint64_t) (UNIX64_FL_ACCMODE | UNIX64_FL_APPEND |
		UNIX64_FL_NONBLOCK)) { return -22; }
	return process_file_set_status64(process, fd,
		(wire & UNIX64_FL_APPEND ? PROCESS_FILE_APPEND64 : 0) |
		(wire & UNIX64_FL_NONBLOCK ? PROCESS_FILE_NONBLOCK64 : 0));
}

static int64_t unix_open64(struct PROCESS64 *process, const char *path, uint64_t flags,
	uint64_t permissions)
{
	char name[VFS_PATH_MAX64];
	int64_t length;
	int status;
	int fd;
	const uint64_t known = UNIX64_OPEN_CLOEXEC | UNIX64_OPEN_WRONLY | UNIX64_OPEN_RDWR |
		UNIX64_OPEN_CREAT | UNIX64_OPEN_TRUNC | UNIX64_OPEN_APPEND | UNIX64_OPEN_EXCL |
		UNIX64_OPEN_MODE | UNIX64_OPEN_DIRECTORY;
	const uint64_t writing = flags & (UNIX64_OPEN_WRONLY | UNIX64_OPEN_RDWR);
	unsigned int backend = 0;
	unsigned int mode;

	if ((flags & ~known) || writing == (UNIX64_OPEN_WRONLY | UNIX64_OPEN_RDWR) ||
		(!writing && (flags & (UNIX64_OPEN_CREAT | UNIX64_OPEN_TRUNC))) ||
		((flags & UNIX64_OPEN_EXCL) && !(flags & UNIX64_OPEN_CREAT))) { return -22; }
	if (flags & UNIX64_OPEN_DIRECTORY) {
		if (writing) { return -21; }
		backend |= FD64_OPEN_DIRECTORY64;
	}
	mode = writing == UNIX64_OPEN_WRONLY ? PROCESS_FILE_WRITE64 :
		(writing ? PROCESS_FILE_READ64 | PROCESS_FILE_WRITE64 : PROCESS_FILE_READ64);
	if (flags & UNIX64_OPEN_APPEND) { mode |= PROCESS_FILE_APPEND64; }
	if (writing) { backend |= FILE_WRITING64; }
	if (flags & UNIX64_OPEN_CREAT) {
		if (!(flags & UNIX64_OPEN_MODE)) { permissions = 0666; }
		backend |= FILE_CREATE64 |
			FD64_OPEN_MODE64(permissions & 07777 & ~(uint64_t) process->umask);
	}
	if (flags & UNIX64_OPEN_TRUNC) { backend |= FILE_TRUNCATE64; }
	if (flags & UNIX64_OPEN_EXCL) { backend |= FD64_OPEN_EXCL; }
	length = copy_string_from_user64(name, sizeof(name), path);
	if (length < 0) { return length; }
	if (length == 0) { return -2; }
	/* The VFS validates the path; FAT then bounds the final name. */
	status = process_file_open_path64(process, name, backend, mode,
		!!(flags & UNIX64_OPEN_CLOEXEC), &fd);
	return status != 0 ? status : fd;
}

/* The lease proves the output writable before any descriptor exists. */
static int64_t unix_pipe64(struct PROCESS64 *process, void *output, uint64_t flags)
{
	struct USER_ACCESS64 access = {0};
	int fds[2];
	int32_t wire[2];
	int status;

	if (flags & ~(uint64_t) (UNIX64_PIPE_CLOEXEC | UNIX64_PIPE_NONBLOCK)) { return -22; }
	status = user_access_begin64(&access, output, sizeof(wire), USER_WRITE64);
	if (status != 0) { return status; }
	status = process_file_pipe64(process,
		flags & UNIX64_PIPE_NONBLOCK ? PROCESS_FILE_NONBLOCK64 : 0,
		!!(flags & UNIX64_PIPE_CLOEXEC), fds);
	if (status == 0) {
		wire[0] = fds[0];
		wire[1] = fds[1];
		status = copy_to_user_access64(&access, wire, sizeof(wire));
	}
	user_access_end64(&access);
	return status;
}

/* Caller holds irq-save. */
static int poll_ready64(const struct PROCESS64 *process, struct UNIX_POLL64 *entries,
	uint64_t count)
{
	int ready = 0;

	for (uint64_t i = 0; i < count; i++) {
		int found = UNIX64_POLLNVAL;

		entries[i].results = 0;
		if (entries[i].fd < 0) { continue; }
		if (valid_fd64(process, (uint64_t) entries[i].fd)) {
			const struct UNIX_FILE64 *file = process->files[entries[i].fd].shared;

			found = file->ops->poll != NULL ? file->ops->poll(file) :
				UNIX64_POLLIN | UNIX64_POLLOUT;
			found &= entries[i].events | UNIX64_POLLERR | UNIX64_POLLHUP;
		}
		entries[i].results = (int16_t) found;
		ready += found != 0;
	}
	return ready;
}

static int64_t unix_poll64(struct PROCESS64 *process, void *user, uint64_t count,
	int64_t timeout, const void *mask)
{
	struct UNIX_POLL64 entries[PROCESS64_MAX_FILES];
	struct USER_ACCESS64 access = {0};
	struct THREAD64_SIGNALS *signals = &process64_current_thread()->signals;
	uint64_t set = 0, irq, elapsed, limit = 0;
	int64_t status = 0;

	if (!signals->poll_again) { signals->poll_start = unix_ticks64(); }
	signals->poll_again = 0;
	if (count > PROCESS64_MAX_FILES) { return -22; }
	if (mask != NULL) { status = copy_from_user64(&set, mask, sizeof(set)); }
	if (status == 0 && count != 0) {
		status = user_access_begin64(&access, user, count * sizeof(entries[0]), USER_WRITE64);
	}
	if (status == 0 && count != 0) {
		status = copy_from_user64(entries, user, count * sizeof(entries[0]));
	}
	if (status != 0) { goto out; }
	/* The current tick is partly over, so one more. */
	if (timeout > 0) { limit = (uint64_t) timeout / 10 + (timeout % 10 != 0) + 1; }
	if (mask != NULL) { signal64_mask_begin64(set); }
	irq = platform_irq_save64();
	do {
		status = poll_ready64(process, entries, count);
		elapsed = unix_ticks64() - signals->poll_start;
		if (status != 0 || (timeout >= 0 && elapsed >= limit)) { break; }
		status = process64_wait_any64(timeout < 0 ? 0 : limit - elapsed);
	} while (status == 0);
	platform_irq_restore64(irq);
	if (status != -4) { signal64_mask_end64(); }
	if (status >= 0 && count != 0 &&
		copy_to_user_access64(&access, entries, count * sizeof(entries[0])) != 0) {
		status = -14;
	}
out:
	user_access_end64(&access);
	return status;
}

static int64_t unix_anon64(struct PROCESS_IMAGE64 *memory,
	uint64_t pointer, uint64_t size, int freeing)
{
	size_t pages, limit, first;
	uint64_t irq;

	if (size == 0 || size % UNIX64_PAGE_SIZE != 0) { return -22; }
	pages = size / UNIX64_PAGE_SIZE;
	limit = memory->heap.size / UNIX64_PAGE_SIZE;
	if (limit > sizeof(memory->anon_pages) / sizeof(memory->anon_pages[0])) { return -12; }
	if (pages > limit) { return freeing ? -22 : -12; }
	if (freeing) {
		if (pointer < memory->heap.base || (pointer - memory->heap.base) %
			UNIX64_PAGE_SIZE != 0) { return -22; }
		first = (pointer - memory->heap.base) / UNIX64_PAGE_SIZE;
		if (first >= limit || pages > limit - first) { return -22; }
		irq = platform_irq_save64();
		if (memory->anon_pages[first] != pages) { pages = 0; }
		memset(&memory->anon_pages[first], 0, pages * sizeof(memory->anon_pages[0]));
		platform_irq_restore64(irq);
		return pages != 0 ? 0 : -22;
	}
	/* It is not mmap/munmap: backing and mappings stay with the image, and
	 * free permits reuse until exec/exit. Threads share it, so pages are taken
	 * first and cleared by their new owner.
	 */
	irq = platform_irq_save64();
	for (first = 0; first <= limit - pages; first++) {
		size_t count;

		for (count = 0; count < pages && memory->anon_pages[first + count] == 0; count++) { }
		if (count != pages) { first += count; continue; }
		memory->anon_pages[first] = (uint16_t) pages;
		for (count = 1; count < pages; count++) { memory->anon_pages[first + count] = UINT16_MAX; }
		platform_irq_restore64(irq);
		memset((void *) (memory->heap_backing + first * UNIX64_PAGE_SIZE), 0, size);
		return (int64_t) (memory->heap.base + first * UNIX64_PAGE_SIZE);
	}
	platform_irq_restore64(irq);
	return -12;
}

static int unix_readdir64(struct UNIX_FILE64 *file, void *output)
{
	struct USER_ACCESS64 access = {0};
	struct UNIX_DIRENT64 entry = {0};
	int status;

	if (file->ops->readdir == NULL) { return -20; }
	status = user_access_begin64(&access, output, sizeof(entry), USER_WRITE64);
	if (status != 0) { return status; }
	status = mutex64_lock(&file->mutex);
	if (status == 0) {
		status = file->ops->readdir(file, &entry);
		if (status == 1) {
			if (copy_to_user_access64(&access, &entry, sizeof(entry)) != 0) { status = -14; }
			else { file->offset = entry.next; }
		}
		(void) mutex64_unlock(&file->mutex);
	}
	user_access_end64(&access);
	return status;
}

/* Calls that sleep on an open file. */
static int64_t file_call64(struct PROCESS64 *process, struct PROCESS64_FILE *file,
	uint64_t number, uint64_t a1, uint64_t a2, uint64_t a3)
{
	int64_t offset = (int64_t) a3;

	switch (number) {
	case UNIX64_SYS_READDIR: return unix_readdir64(file->shared, (void *) a1);
	case UNIX64_SYS_READ: return unix_io64(file, (void *) a1, a2, 0, NULL);
	case UNIX64_SYS_WRITE: return unix_io64(file, (void *) a1, a2, 1, NULL);
	case UNIX64_SYS_PREAD: return unix_io64(file, (void *) a1, a2, 0, &offset);
	case UNIX64_SYS_PWRITE: return unix_io64(file, (void *) a1, a2, 1, &offset);
	case UNIX64_SYS_FSTAT: return unix_stat64(process, file, NULL, (void *) a1);
	case UNIX64_SYS_ISATTY: return process_file_tty64(file) ? 0 : -25;
	case UNIX64_SYS_TTY_CONTROL: return tty64_control(file, a1, a2, a3);
	case UNIX64_SYS_SEEK:
		return a2 > 2 ? -22 : process_file_seek64(file, (int64_t) a1, (int) a2);
	case UNIX64_SYS_FCHMOD:
		return unix_change_attr64(process, file, NULL, a1, VFS_KEEP64, VFS_KEEP64);
	case UNIX64_SYS_FCHOWN:
		return unix_change_attr64(process, file, NULL, VFS_KEEP64, a1, a2);
	case UNIX64_SYS_FTRUNCATE: return process_file_truncate64(file, (int64_t) a1);
	default: return process_file_sync64(file);
	}
}

int64_t unix_bridge_call64(struct PROCESS64 *process, uint64_t number,
	uint64_t a0, uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4,
	uint64_t a5)
{
	struct PROCESS64_FILE held = {0};
	int64_t result;
	int status;
	int cloexec;
	int newfd;

	switch (number) {
	case UNIX64_SYS_SIGNAL_SET: return process64_signal_set64(a0, a1);
	case UNIX64_SYS_SIGNAL_SEND: return process64_signal_send64((int64_t) a0);
	case UNIX64_SYS_SIGACTION: return signal64_action(a0, (const void *) a1, (void *) a2);
	case UNIX64_SYS_SIGMASK: return signal64_mask(a0, a1);
	case UNIX64_SYS_SIGPENDING: return signal64_pending();
	case UNIX64_SYS_SIGSUSPEND: return signal64_suspend(a0);
	case UNIX64_SYS_KILL: return signal64_kill((int64_t) a0, a1);
	case UNIX64_SYS_SETPGID: return job64_setpgid((int64_t) a0, (int64_t) a1);
	case UNIX64_SYS_GETPGID: return job64_getpgid((int64_t) a0);
	case UNIX64_SYS_SETSID: return job64_setsid();
	case UNIX64_SYS_GETSID: return job64_getsid((int64_t) a0);
	case UNIX64_SYS_FUTEX_WAIT: return unix_futex_wait64(a0, (int32_t) a1, a2);
	case UNIX64_SYS_FUTEX_WAKE: return unix_futex_wake64(a0);
	case UNIX64_SYS_CLOCK_GET: return unix_clock_get64(a0, a1);
	case UNIX64_SYS_ITIMER: return signal64_itimer((const void *) a0, (void *) a1);
	case UNIX64_SYS_NEW_WINDOW:
		if (process->console == NULL) { return -25; }
		return console64_create() != NULL ? 0 : -11;
	case UNIX64_SYS_POWEROFF:
		if (credentials64_current()->uid[UNIX64_ID_EFFECTIVE] != 0) { return -1; }
		if (process->console == NULL) { return -25; }
		shutdown64(process->console);
		return -5;
	case UNIX64_SYS_FREE_KIB: return (int64_t) (memman64_total(&memman64) / 1024);
	case UNIX64_SYS_TASK_COUNT: {
		uint64_t irq = platform_irq_save64();
		int count = 0;

		for (size_t i = 0; i < MAX_TASKS64; i++) {
			count += taskctl64.tasks0[i].flags != TASK64_FLAGS_UNUSED;
		}
		platform_irq_restore64(irq);
		return count;
	}
	case UNIX64_SYS_GETPID: return process->pid;
	case UNIX64_SYS_GETPPID: return process->parent_pid;
	case UNIX64_SYS_WAITPID: return process64_wait_user64((int64_t) a0, (void *) a1, a2);
	case UNIX64_SYS_THREAD_ID: return process64_current_thread()->tid;
	case UNIX64_SYS_THREAD_KILL: return signal64_kill_thread((int64_t) a0, a1);
	case UNIX64_SYS_READDIR:
	case UNIX64_SYS_READ: case UNIX64_SYS_WRITE: case UNIX64_SYS_PREAD:
	case UNIX64_SYS_PWRITE: case UNIX64_SYS_FSTAT: case UNIX64_SYS_ISATTY:
	case UNIX64_SYS_TTY_CONTROL: case UNIX64_SYS_SEEK: case UNIX64_SYS_FTRUNCATE:
	case UNIX64_SYS_FSYNC: case UNIX64_SYS_FCHMOD: case UNIX64_SYS_FCHOWN:
		status = process_file_hold64(process, a0, &held);
		if (status != 0) { return status; }
		result = file_call64(process, &held, number, a1, a2, a3);
		process_file_close64(&held);
		return result;
	case UNIX64_SYS_OPEN: return unix_open64(process, (const char *) a0, a1, a2);
	case UNIX64_SYS_STAT: return unix_stat64(process, NULL, (const char *) a0, (void *) a1);
	case UNIX64_SYS_TRUNCATE: return unix_truncate64(process, (const char *) a0, (int64_t) a1);
	case UNIX64_SYS_CHDIR: return unix_chdir64(process, (const char *) a0);
	case UNIX64_SYS_GETCWD: return unix_getcwd64(process, (void *) a0, a1);
	case UNIX64_SYS_UNLINK: return unix_change64(process, VFS_UNLINK64, (const char *) a0, NULL);
	case UNIX64_SYS_RMDIR: return unix_change64(process, VFS_RMDIR64, (const char *) a0, NULL);
	case UNIX64_SYS_MKDIR:
		return unix_change64(process, VFS_MKDIR64 |
			VFS_MKDIR_MODE64(a1 & 07777 & ~(uint64_t) process->umask), (const char *) a0, NULL);
	case UNIX64_SYS_RENAME:
		return unix_change64(process, VFS_RENAME64, (const char *) a0, (const char *) a1);
	case UNIX64_SYS_LINK:
		return unix_change64(process, VFS_LINK64, (const char *) a0, (const char *) a1);
	case UNIX64_SYS_PIPE: return unix_pipe64(process, (void *) a0, a1);
	case UNIX64_SYS_POLL:
		return unix_poll64(process, (void *) a0, a1, (int64_t) a2, (const void *) a3);
	case UNIX64_SYS_DUP2:
		if (!valid_fd64(process, a0) || a1 >= PROCESS64_MAX_FILES) { return -9; }
		status = process_file_dup264(process, (int) a0, (int) a1);
		return status != 0 ? status : (int64_t) a1;
	case UNIX64_SYS_FCNTL:
		/* Validate full-width wire values before narrowing to internal ints. */
		if (!valid_fd64(process, a0)) { return -9; }
		if (a1 == UNIX64_F_DUPFD || a1 == UNIX64_F_DUPFD_CLOEXEC) {
			if (a2 >= PROCESS64_MAX_FILES) { return -22; }
			status = process_file_dup64(process, (int) a0, (int) a2,
				a1 == UNIX64_F_DUPFD_CLOEXEC, &newfd);
			return status != 0 ? status : newfd;
		}
		if (a1 == UNIX64_F_GETFL) { return unix_getfl64(process, (int) a0); }
		if (a1 == UNIX64_F_SETFL) { return unix_setfl64(process, (int) a0, a2); }
		if (a1 == UNIX64_F_GETFD) {
			status = process_file_get_cloexec64(process, (int) a0, &cloexec);
			return status != 0 ? status : (cloexec ? UNIX64_FD_CLOEXEC : 0);
		}
		if (a1 != UNIX64_F_SETFD || (a2 & ~(uint64_t) UNIX64_FD_CLOEXEC)) {
			return -22;
		}
		return process_file_set_cloexec64(process, (int) a0, !!(a2 & UNIX64_FD_CLOEXEC));
	case UNIX64_SYS_ANON_ALLOC: return unix_anon64(process->memory, 0, a0, 0);
	case UNIX64_SYS_ANON_FREE: return unix_anon64(process->memory, a0, a1, 1);
	case UNIX64_SYS_MMAP: return unix_mmap64(process, a0, a1, a2, a3, a4, a5);
	case UNIX64_SYS_MUNMAP: return unix_munmap64(process, a0, a1);
	case UNIX64_SYS_MPROTECT: return unix_mprotect64(process, a0, a1, a2);
	case UNIX64_SYS_CREDENTIALS: return credentials64_get((void *) a0);
	case UNIX64_SYS_SET_IDS: return credentials64_set_ids(a0, a1, a2, a3);
	case UNIX64_SYS_UMASK: return unix_umask64(process, a0);
	case UNIX64_SYS_CHMOD:
		return unix_change_attr64(process, NULL, (const char *) a0, a1, VFS_KEEP64, VFS_KEEP64);
	case UNIX64_SYS_CHOWN:
		return unix_change_attr64(process, NULL, (const char *) a0, VFS_KEEP64, a1, a2);
	case UNIX64_SYS_ACCESS: return unix_access64(process, (const char *) a0, a1);
	case UNIX64_SYS_SET_GROUPS: return credentials64_set_groups(a0, (const void *) a1);
	case UNIX64_SYS_MSYNC: return unix_msync64(process, a0, a1, a2);
	case UNIX64_SYS_CLOSE:
		if (a0 >= PROCESS64_MAX_FILES) { return -9; }
		return process_fd_close64(process, (int) a0);
	case UNIX64_SYS_SOCKET: case UNIX64_SYS_SOCKETPAIR: case UNIX64_SYS_BIND:
	case UNIX64_SYS_LISTEN: case UNIX64_SYS_ACCEPT: case UNIX64_SYS_CONNECT:
	case UNIX64_SYS_SHUTDOWN: case UNIX64_SYS_SEND: case UNIX64_SYS_RECEIVE:
	case UNIX64_SYS_SOCKET_NAME: case UNIX64_SYS_SOCKET_OPTION:
		return socket64_call(process, number, a0, a1, a2, a3);
	case UNIX64_SYS_SYNC: return fd64_fsync_checked(NULL);
	default: return -38;
	}
}
