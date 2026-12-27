#ifndef MOWKOW64_PROCESS_FILE64_H
#define MOWKOW64_PROCESS_FILE64_H

#include <process64.h>
#include <mutex64.h>

struct UNIX_FILE64;
struct PIPE64;
struct SOCKET64;
struct TTY64;

/* Immutable for the OFD lifetime. Called in task context; callbacks may sleep
 * but must not reacquire the OFD mutex or access user memory. Seekable OFDs
 * hold that mutex around every callback. Streams (no seek) have no shared
 * cursor and synchronize internally, so a blocked reader never stalls a writer.
 * Missing read/write is EBADF (wrong direction); missing seek is ESPIPE;
 * missing truncate/sync is EINVAL (not a regular file); missing
 * read_at/write_at is ESPIPE. Positional callbacks never move the cursor.
 * Read/write/seek return signed count/offset or errno; stat/truncate/sync
 * return 0 or errno. Failed seek must preserve backend state. Stat writes only its
 * snapshot. Truncate keeps the cursor; FAT, which has no holes, clamps it to
 * a shrunken EOF. Release, optional, runs once under irq-save when the last
 * reference goes; it must not sleep. Poll, optional, returns UNIX64_POLL* bits
 * under irq-save; whatever changes them ends in process64_wake_on64(). Files
 * without it never block.
 */
struct PROCESS_FILE_OPS64 {
	int64_t (*read)(struct UNIX_FILE64 *file, void *buffer, size_t size);
	int64_t (*write)(struct UNIX_FILE64 *file, const void *buffer, size_t size);
	int64_t (*seek)(struct UNIX_FILE64 *file, int64_t offset, int whence);
	int (*stat)(struct UNIX_FILE64 *file, struct FILE_INFO64 *info);
	int (*truncate)(struct UNIX_FILE64 *file, int64_t size);
	int (*sync)(struct UNIX_FILE64 *file);
	int64_t (*read_at)(struct UNIX_FILE64 *file, void *buffer, size_t size,
		int64_t offset);
	int64_t (*write_at)(struct UNIX_FILE64 *file, const void *buffer, size_t size,
		int64_t offset);
	void (*release)(struct UNIX_FILE64 *file);
	/* Under the OFD mutex. The caller commits entry->next after copyout. */
	int (*readdir)(struct UNIX_FILE64 *file, struct UNIX_DIRENT64 *entry);
	int (*poll)(const struct UNIX_FILE64 *file);
};

#define PROCESS_FILE_READ64 1U
#define PROCESS_FILE_WRITE64 2U
#define PROCESS_FILE_APPEND64 4U
#define PROCESS_FILE_NONBLOCK64 8U
#define PROCESS_FILE_STATUS64 (PROCESS_FILE_APPEND64 | PROCESS_FILE_NONBLOCK64)

/* OFD: task context, lock before the FAT/cache mutex.
 * An installed descriptor retains a reference through sleeping I/O. One
 * execution flow per process; close/exec cannot race that process's syscall.
 */
struct UNIX_FILE64 {
	unsigned int references;
	/* PROCESS_FILE_* bits. Access bits are fixed at open; APPEND/NONBLOCK
	 * change under irq-save and each operation snapshots them once.
	 */
	unsigned int flags;
	struct MUTEX64 mutex;
	/* FAT by default; a VFS open callback may replace it. */
	const struct PROCESS_FILE_OPS64 *ops;
	struct FDHANDLE64 handle;
	/* Legacy console streams only; outlived by every process that can share the OFD. */
	struct CONSOLE64 *console;
	/* UNIX terminals only; holds a reference. */
	struct TTY64 *tty;
	/* Pipe ends only; see pipe64.c. */
	struct PIPE64 *pipe;
	/* Sockets only; see socket64.c. */
	struct SOCKET64 *socket;
	/* Node-backed files (tmpfs): a reference dropped with the last OFD
	 * reference, and the shared cursor under the OFD mutex.
	 */
	struct VFS_NODE64 *node;
	int64_t offset;
};

/* OFDs in the system. A table never filled costs nothing. */
#define PROCESS_FILE_POOL64 256

int process_file_inherit64(struct PROCESS64 *parent, struct PROCESS64 *child);
/* Install console stdio in an unpublished process with an empty table:
 * fd 0 is a read-only input OFD and fds 1/2 share one write-only output OFD.
 * Returns 0 or -ENFILE, leaving the table empty on failure.
 */
int process_file_stdio64(struct PROCESS64 *process, struct CONSOLE64 *console);
/* Make a reserved OFD a stream on the calling process's controlling terminal,
 * in the directions its access bits allow; for /dev's open callback. Task
 * context. Returns 0, or -ENXIO without one, leaving the OFD unchanged.
 */
int process_file_console64(struct UNIX_FILE64 *file);
/* Nonzero when an open descriptor names a console stream. irq-safe snapshot. */
int process_file_tty64(const struct PROCESS64_FILE *file);
/* Turn a legacy process's console streams into streams of `tty`, as it execs its
 * first UNIX image. Each takes a reference. Caller holds irq-save.
 */
void process_file_set_terminal64(struct PROCESS64 *process, struct TTY64 *tty);
/* The UNIX terminal an open descriptor or a master names, borrowed, or NULL. */
struct TTY64 *process_file_terminal64(const struct PROCESS64_FILE *file);
/* Validate an open descriptor's access mode for one direction without I/O:
 * 0 or -EBADF.
 */
int process_file_check64(const struct PROCESS64_FILE *file, int writing);
/* name is a kernel-owned snapshot; flags use fd64_open_checked's contract.
 * mode is the initial OFD access plus optional APPEND; FILE_WRITING64 must be
 * set exactly when mode grants write access, otherwise EINVAL.
 * Reserve an OFD before backend I/O, publish the FD/output only on success.
 * Task context; takes the lowest free slot, which is reserved meanwhile.
 */
int process_file_open64(struct PROCESS64 *process, const char *name,
	unsigned int flags, unsigned int mode, int cloexec, int *newfd);
/* process_file_open64() for a UNIX path, resolved through the VFS from the
 * process's working directory by vfs_open_path64(); same flags, mode,
 * ownership and errors.
 */
int process_file_open_path64(struct PROCESS64 *process, const char *path,
	unsigned int flags, unsigned int mode, int cloexec, int *newfd);
/* Open `path` as process_file_open_path64() would, but into the caller's
 * storage instead of a pool OFD and descriptor. No other task can reach it, so
 * its callbacks run without the OFD mutex. On success the caller must close it.
 */
int process_file_open_private64(struct PROCESS64 *process, struct UNIX_FILE64 *file,
	const char *path, unsigned int flags);
void process_file_close_private64(struct UNIX_FILE64 *file);
/* UNIX TRUNCATE: open `path` for writing through a private OFD, resize it
 * with the truncate callback and close it. Returns 0 or errno.
 */
int process_file_truncate_path64(struct PROCESS64 *process, const char *path,
	int64_t size);
/* Legacy backend sequencing; flags are FILE_CREATE64/FILE_TRUNCATE64.
 * Always read/write.
 * Never returns a stdio slot. Returns errno-style failures; the syscall
 * boundary maps legacy errors.
 */
int process_file_open_legacy64(struct PROCESS64 *process, const char *name,
	unsigned int flags, int *newfd);
/* Create a pipe and install its read end in fds[0] and its write end in
 * fds[1], the two lowest free slots. flags may hold PROCESS_FILE_NONBLOCK64.
 * Returns 0, -EMFILE, -ENFILE or -ENOMEM, changing nothing on failure.
 */
int process_file_pipe64(struct PROCESS64 *process, unsigned int flags, int cloexec,
	int fds[2]);
/* Install a socket's one OFD, which owns it from then on, in the lowest free
 * slot. flags as for a pipe. Caller holds irq-save. Returns 0, -EMFILE or
 * -ENFILE.
 */
int process_file_socket64(struct PROCESS64 *process, struct SOCKET64 *socket,
	unsigned int flags, int cloexec, int *newfd);
/* A sibling thread may close or replace a descriptor at any time. Copy it with
 * a reference of its own to `held`, for a whole operation; end that with
 * process_file_close64(held). 0 or -EBADF.
 */
int process_file_hold64(struct PROCESS64 *process, uint64_t fd, struct PROCESS64_FILE *held);
/* The working directory with a reference for vfs_node_put64(), or NULL for "/". */
struct VFS_NODE64 *process_file_cwd64(struct PROCESS64 *process);
/* Descriptor duplication over every slot, including stdio. Task context only.
 * Both return 0 or errno; dup2 onto a slot an open has reserved is -EBUSY.
 * dup chooses the lowest free slot >= minimum and writes a kernel-owned newfd
 * only on success. dup2 atomically replaces its target and clears CLOEXEC;
 * self-dup preserves it. Failure preserves target.
 */
int process_file_dup64(struct PROCESS64 *process, int oldfd, int minimum,
	int cloexec, int *newfd);
int process_file_dup264(struct PROCESS64 *process, int oldfd, int newfd);
/* Same task/table ownership as dup. CLOEXEC is 0 or 1 per descriptor.
 * Get writes its kernel-owned output only on success; set preserves aliases.
 */
int process_file_get_cloexec64(struct PROCESS64 *process, int fd, int *cloexec);
int process_file_set_cloexec64(struct PROCESS64 *process, int fd, int cloexec);
/* Same task/table ownership as dup. Status is per OFD, shared by every alias.
 * Get writes PROCESS_FILE_* bits only on success. Set replaces APPEND/NONBLOCK
 * and keeps access bits; other bits are EINVAL.
 */
int process_file_get_status64(struct PROCESS64 *process, int fd, unsigned int *flags);
int process_file_set_status64(struct PROCESS64 *process, int fd, unsigned int flags);
/* Close an open stdio/file descriptor under the same task/table ownership.
 * Returns 0, -EBADF for closed/out-of-range FD, or -EINVAL for NULL process.
 * Clears descriptor flags; aliases retain their OFD and offset.
 */
int process_fd_close64(struct PROCESS64 *process, int fd);
void process_file_close64(struct PROCESS64_FILE *file);
void process_files_close64(struct PROCESS64 *process, int cloexec_only);
/* Read once into a kernel-owned buffer, holding a seekable OFD's cursor mutex.
 * Task context; caller retains the descriptor through sleeping I/O and owns
 * buffer capacity. Returns signed byte count/errno. Errors may advance offset;
 * caller must discard buffer contents on error. No user-memory access here.
 */
int64_t process_file_read64(struct PROCESS64_FILE *file, void *buffer, size_t size);
/* Same task/descriptor ownership as read, from a kernel-owned buffer. Returns a
 * partial count or errno. APPEND moves a seekable cursor to EOF first under the
 * same mutex. FAT failures are EIO/EROFS/EFBIG/ENOSPC.
 */
int64_t process_file_write64(struct PROCESS64_FILE *file, const void *buffer,
	size_t size);
/* Same task/descriptor ownership as read. whence: 0=start, 1=current, 2=end.
 * Returns new offset/errno; errors preserve the entire shared cursor state.
 * Negative positions are EINVAL; positions beyond EOF remain ENOTSUP.
 */
int64_t process_file_seek64(struct PROCESS64_FILE *file, int64_t offset, int whence);
/* Checked metadata snapshot, same task/descriptor ownership as read.
 * Kernel-owned output is published only on success; returns 0 or errno.
 */
int process_file_stat64(struct PROCESS64_FILE *file, struct FILE_INFO64 *info);
/* Resize under the same task/descriptor ownership as read. Requires write
 * access (EBADF) and a truncate callback (EINVAL). Returns 0 or errno.
 */
int process_file_truncate64(struct PROCESS64_FILE *file, int64_t size);
/* Make the file's data and metadata durable on the device, under the same
 * ownership as read. Any access mode; EINVAL without a sync callback.
 */
int process_file_sync64(struct PROCESS64_FILE *file);
/* Positional I/O with read/write's ownership and buffer rules; the shared
 * offset never moves. Wrong direction is EBADF, a negative offset EINVAL, an
 * OFD without positional callbacks ESPIPE, pwrite on an APPEND OFD ENOTSUP.
 */
int64_t process_file_pread64(struct PROCESS64_FILE *file, void *buffer, size_t size,
	int64_t offset);
int64_t process_file_pwrite64(struct PROCESS64_FILE *file, const void *buffer,
	size_t size, int64_t offset);

#endif
