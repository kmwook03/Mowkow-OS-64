/* mlibc 6.3.1 adapter. No Linux gate and no legacy CRT dependencies. */
#include <errno.h>
#include <mlibc/all-sysdeps.hpp>
#include <mowkow/syscall64.h>
#include <stdint.h>
#include <string.h>
#include <sys/stat.h>

namespace {
int64_t call(uint64_t number, uint64_t a = 0, uint64_t b = 0, uint64_t c = 0,
	uint64_t d = 0)
{
	return unix64_syscall6(number, a, b, c, d, 0, 0);
}

int rounded_size(size_t size, size_t *rounded)
{
	if (!size || size > SIZE_MAX - (UNIX64_PAGE_SIZE - 1)) { return EINVAL; }
	*rounded = (size + UNIX64_PAGE_SIZE - 1) & ~(size_t) (UNIX64_PAGE_SIZE - 1);
	return 0;
}
}

namespace mlibc {
void sys_libc_log(const char *message)
{
	size_t length = strlen(message);
	(void) call(UNIX64_SYS_WRITE, 2, (uintptr_t) message, length);
	(void) call(UNIX64_SYS_WRITE, 2, (uintptr_t) "\n", 1);
}

[[noreturn]] void sys_exit(int status)
{
	(void) call(UNIX64_SYS_EXIT, status);
	__builtin_trap();
}

[[noreturn]] void sys_libc_panic() { sys_exit(127); }

int sys_tcb_set(void *pointer)
{
	return unix64_result_errno(call(UNIX64_SYS_TCB_SET, (uintptr_t) pointer));
}

/* Process-local identity: exactly one thread and private futexes until B1. */
int sys_futex_tid() { return 1; }

int sys_futex_wait(int *pointer, int expected, const struct timespec *timeout)
{
	struct UNIX_TIMESPEC64 time;
	if (timeout) { time = {timeout->tv_sec, timeout->tv_nsec}; }
	return unix64_result_errno(call(UNIX64_SYS_FUTEX_WAIT, (uintptr_t) pointer,
		(uint32_t) expected, timeout ? (uintptr_t) &time : 0));
}

int sys_futex_wake(int *pointer)
{
	return unix64_result_errno(call(UNIX64_SYS_FUTEX_WAKE, (uintptr_t) pointer));
}

int sys_anon_allocate(size_t size, void **pointer)
{
	size_t rounded;
	int error = rounded_size(size, &rounded);
	if (error) { return error; }
	int64_t result = call(UNIX64_SYS_ANON_ALLOC, rounded);
	error = unix64_result_errno(result);
	if (!error) { *pointer = (void *) result; }
	return error;
}

int sys_anon_free(void *pointer, size_t size)
{
	size_t rounded;
	int error = rounded_size(size, &rounded);
	return error ? error : unix64_result_errno(call(UNIX64_SYS_ANON_FREE,
		(uintptr_t) pointer, rounded));
}

int sys_vm_map(void *, size_t, int, int, int, off_t, void **) { return ENOSYS; }
int sys_vm_unmap(void *, size_t) { return ENOSYS; }
int sys_clock_get(int clock, time_t *seconds, long *nanoseconds)
{
	if (clock != CLOCK_MONOTONIC) { return ENOTSUP; }
	struct UNIX_TIMESPEC64 time;
	int error = unix64_result_errno(call(UNIX64_SYS_CLOCK_GET, (uintptr_t) &time));
	if (!error) { *seconds = time.seconds; *nanoseconds = time.nanoseconds; }
	return error;
}

/* 6.3.1's PthreadSignalInstaller explicitly accepts ENOSYS to opt out of
 * cancellation. Do not accept a handler without a delivery/return protocol.
 */
int sys_sigaction(int, const struct sigaction *, struct sigaction *) { return ENOSYS; }

/* FAT has no permission bits, so mode is ignored. Other flags are unsupported
 * until the VFS; O_RDONLY with O_CREAT/O_TRUNC and O_EXCL without O_CREAT are
 * EINVAL.
 */
int sys_open(const char *path, int flags, mode_t, int *fd)
{
	if (flags & ~(O_CLOEXEC | O_ACCMODE | O_CREAT | O_EXCL | O_TRUNC | O_APPEND)) {
		return ENOTSUP;
	}
	int access = flags & O_ACCMODE;
	if (access != O_RDONLY && access != O_WRONLY && access != O_RDWR) { return EINVAL; }
	uint64_t wire = (access == O_WRONLY ? UNIX64_OPEN_WRONLY : 0) |
		(access == O_RDWR ? UNIX64_OPEN_RDWR : 0) |
		((flags & O_CLOEXEC) ? UNIX64_OPEN_CLOEXEC : 0) |
		((flags & O_CREAT) ? UNIX64_OPEN_CREAT : 0) |
		((flags & O_TRUNC) ? UNIX64_OPEN_TRUNC : 0) |
		((flags & O_APPEND) ? UNIX64_OPEN_APPEND : 0) |
		((flags & O_EXCL) ? UNIX64_OPEN_EXCL : 0);
	int64_t result = call(UNIX64_SYS_OPEN, (uintptr_t) path, wire);
	int error = unix64_result_errno(result);
	if (!error) { *fd = (int) result; }
	return error;
}

/* dup3 flags are unsupported; the Linux option that passes them is disabled. */
int sys_dup(int fd, int flags, int *newfd)
{
	if (flags & ~O_CLOEXEC) { return EINVAL; }
	int64_t result = call(UNIX64_SYS_FCNTL, fd,
		(flags & O_CLOEXEC) ? UNIX64_F_DUPFD_CLOEXEC : UNIX64_F_DUPFD, 0);
	int error = unix64_result_errno(result);
	if (!error) { *newfd = (int) result; }
	return error;
}

int sys_pipe(int *fds, int flags)
{
	int32_t wire[2];

	if (flags & ~(O_CLOEXEC | O_NONBLOCK)) { return EINVAL; }
	int error = unix64_result_errno(call(UNIX64_SYS_PIPE, (uintptr_t) wire,
		((flags & O_CLOEXEC) ? UNIX64_PIPE_CLOEXEC : 0) |
		((flags & O_NONBLOCK) ? UNIX64_PIPE_NONBLOCK : 0)));
	if (!error) { fds[0] = wire[0]; fds[1] = wire[1]; }
	return error;
}

int sys_dup2(int fd, int flags, int newfd)
{
	if (flags) { return EINVAL; }
	return unix64_result_errno(call(UNIX64_SYS_DUP2, fd, newfd));
}

/* Translate libc F_* and FD_CLOEXEC explicitly; the wire is not a libc ABI. */
int sys_fcntl(int fd, int request, va_list args, int *result)
{
	uint64_t command;
	uint64_t argument = 0;

	switch (request) {
	case F_DUPFD:
	case F_DUPFD_CLOEXEC: {
		int minimum = va_arg(args, int);
		if (minimum < 0) { return EINVAL; }
		command = request == F_DUPFD ? UNIX64_F_DUPFD : UNIX64_F_DUPFD_CLOEXEC;
		argument = (uint64_t) minimum;
		break;
	}
	case F_GETFD: command = UNIX64_F_GETFD; break;
	case F_GETFL: command = UNIX64_F_GETFL; break;
	case F_SETFL: {
		int flags = va_arg(args, int);
		if (flags & ~(O_ACCMODE | O_APPEND | O_NONBLOCK)) { return EINVAL; }
		command = UNIX64_F_SETFL;
		argument = ((flags & O_APPEND) ? UNIX64_FL_APPEND : 0) |
			((flags & O_NONBLOCK) ? UNIX64_FL_NONBLOCK : 0);
		break;
	}
	case F_SETFD: {
		int flags = va_arg(args, int);
		if (flags & ~FD_CLOEXEC) { return EINVAL; }
		command = UNIX64_F_SETFD;
		argument = (flags & FD_CLOEXEC) ? UNIX64_FD_CLOEXEC : 0;
		break;
	}
	default: return EINVAL;
	}
	int64_t value = call(UNIX64_SYS_FCNTL, fd, command, argument);
	int error = unix64_result_errno(value);
	if (error) { return error; }
	if (request == F_GETFD) {
		*result = (value & UNIX64_FD_CLOEXEC) ? FD_CLOEXEC : 0;
	} else if (request == F_GETFL) {
		uint64_t access = value & UNIX64_FL_ACCMODE;
		*result = (access == UNIX64_FL_WRONLY ? O_WRONLY :
			access == UNIX64_FL_RDWR ? O_RDWR : O_RDONLY) |
			((value & UNIX64_FL_APPEND) ? O_APPEND : 0) |
			((value & UNIX64_FL_NONBLOCK) ? O_NONBLOCK : 0);
	} else {
		*result = (int) value;
	}
	return 0;
}

/* No dirfd until the VFS: fds, plain paths and AT_FDCWD only. No symlinks
 * exist, so AT_SYMLINK_NOFOLLOW changes nothing. Translate field by field.
 */
int sys_stat(fsfd_target target, int fd, const char *path, int flags, struct stat *out)
{
	if (flags & ~(AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH)) { return EINVAL; }
	struct UNIX_STAT64 wire = {};
	int64_t result;
	if (target == fsfd_target::fd ||
		(target == fsfd_target::fd_path && (flags & AT_EMPTY_PATH) && !*path)) {
		result = call(UNIX64_SYS_FSTAT, fd, (uintptr_t) &wire);
	} else if (target == fsfd_target::path ||
		(target == fsfd_target::fd_path && fd == AT_FDCWD)) {
		result = call(UNIX64_SYS_STAT, (uintptr_t) path, (uintptr_t) &wire);
	} else {
		return ENOTSUP;
	}
	int error = unix64_result_errno(result);
	if (error) { return error; }
	uint32_t type = wire.mode & UNIX64_S_IFMT;
	*out = {};
	out->st_dev = wire.device;
	out->st_ino = wire.inode;
	out->st_nlink = wire.links;
	out->st_mode = (type == UNIX64_S_IFDIR ? S_IFDIR : type == UNIX64_S_IFCHR ? S_IFCHR :
		type == UNIX64_S_IFIFO ? S_IFIFO :
		type == UNIX64_S_IFREG ? S_IFREG : 0) | (wire.mode & 07777);
	out->st_uid = wire.uid;
	out->st_gid = wire.gid;
	out->st_rdev = wire.special_device;
	out->st_size = wire.size;
	out->st_blksize = wire.block_size;
	out->st_blocks = wire.blocks;
	out->st_atim = {wire.access_time.seconds, wire.access_time.nanoseconds};
	out->st_mtim = {wire.modify_time.seconds, wire.modify_time.nanoseconds};
	out->st_ctim = {wire.change_time.seconds, wire.change_time.nanoseconds};
	return 0;
}

int sys_close(int fd) { return unix64_result_errno(call(UNIX64_SYS_CLOSE, fd)); }
int sys_isatty(int fd) { return unix64_result_errno(call(UNIX64_SYS_ISATTY, fd)); }

int sys_read(int fd, void *buffer, size_t size, ssize_t *count)
{
	int64_t result = call(UNIX64_SYS_READ, fd, (uintptr_t) buffer, size);
	int error = unix64_result_errno(result);
	if (!error) { *count = result; }
	return error;
}

int sys_write(int fd, const void *buffer, size_t size, ssize_t *count)
{
	int64_t result = call(UNIX64_SYS_WRITE, fd, (uintptr_t) buffer, size);
	int error = unix64_result_errno(result);
	if (!error) { *count = result; }
	return error;
}

int sys_pread(int fd, void *buffer, size_t size, off_t offset, ssize_t *count)
{
	int64_t result = call(UNIX64_SYS_PREAD, fd, (uintptr_t) buffer, size, offset);
	int error = unix64_result_errno(result);
	if (!error) { *count = result; }
	return error;
}

int sys_pwrite(int fd, const void *buffer, size_t size, off_t offset, ssize_t *count)
{
	int64_t result = call(UNIX64_SYS_PWRITE, fd, (uintptr_t) buffer, size, offset);
	int error = unix64_result_errno(result);
	if (!error) { *count = result; }
	return error;
}

int sys_seek(int fd, off_t offset, int whence, off_t *position)
{
	int64_t result = call(UNIX64_SYS_SEEK, fd, offset, whence);
	int error = unix64_result_errno(result);
	if (!error) { *position = result; }
	return error;
}

/* size_t carries off_t bits; the kernel rejects a negative length (EINVAL). */
int sys_ftruncate(int fd, size_t size)
{
	return unix64_result_errno(call(UNIX64_SYS_FTRUNCATE, fd, size));
}

int sys_chdir(const char *path)
{
	return unix64_result_errno(call(UNIX64_SYS_CHDIR, (uintptr_t) path));
}

/* mlibc aborts on a missing sysdep. Opening a directory is EISDIR, so no
 * fd names one yet: a valid fd is ENOTDIR, FSTAT supplies EBADF.
 */
int sys_fchdir(int fd)
{
	UNIX_STAT64 wire = {};
	int error = unix64_result_errno(call(UNIX64_SYS_FSTAT, fd, (uintptr_t) &wire));
	return error ? error : ENOTDIR;
}

/* The kernel returns the length; libc only wants success. */
int sys_getcwd(char *buffer, size_t size)
{
	return unix64_result_errno(call(UNIX64_SYS_GETCWD, (uintptr_t) buffer, size));
}

/* Hook added by 0002-path-truncate.patch; 6.3.1 truncate() aborted. */
int sys_truncate(const char *path, off_t length)
{
	return unix64_result_errno(call(UNIX64_SYS_TRUNCATE, (uintptr_t) path, length));
}

/* No directory fds yet: only AT_FDCWD names a directory. mode is ignored. */
int sys_unlinkat(int fd, const char *path, int flags)
{
	if (fd != AT_FDCWD) { return ENOTDIR; }
	if (flags & ~AT_REMOVEDIR) { return EINVAL; }
	return unix64_result_errno(call(flags ? UNIX64_SYS_RMDIR : UNIX64_SYS_UNLINK,
		(uintptr_t) path));
}

int sys_rmdir(const char *path)
{
	return unix64_result_errno(call(UNIX64_SYS_RMDIR, (uintptr_t) path));
}

int sys_mkdir(const char *path, mode_t)
{
	return unix64_result_errno(call(UNIX64_SYS_MKDIR, (uintptr_t) path));
}

int sys_rename(const char *path, const char *new_path)
{
	return unix64_result_errno(call(UNIX64_SYS_RENAME, (uintptr_t) path,
		(uintptr_t) new_path));
}

int sys_link(const char *old_path, const char *new_path)
{
	return unix64_result_errno(call(UNIX64_SYS_LINK, (uintptr_t) old_path,
		(uintptr_t) new_path));
}

int sys_fsync(int fd) { return unix64_result_errno(call(UNIX64_SYS_FSYNC, fd)); }
/* FAT metadata is tiny; data-only sync would save nothing. */
int sys_fdatasync(int fd) { return sys_fsync(fd); }
/* POSIX sync() has no error channel; dirty data stays cached on failure. */
void sys_sync() { (void) call(UNIX64_SYS_SYNC); }

int sys_fork(pid_t *child)
{
	int64_t result = call(UNIX64_SYS_FORK);
	int error = unix64_result_errno(result);
	if (!error) { *child = (pid_t) result; }
	return error;
}

int sys_waitpid(pid_t pid, int *status, int flags, struct rusage *usage, pid_t *child)
{
	if (usage) { return ENOTSUP; }
	if (flags & ~WNOHANG) { return EINVAL; }
	int64_t result = call(UNIX64_SYS_WAITPID, (int64_t) pid, (uintptr_t) status,
		(flags & WNOHANG) ? UNIX64_WAIT_NOHANG : 0);
	int error = unix64_result_errno(result);
	if (!error) { *child = (pid_t) result; }
	return error;
}

pid_t sys_getpid() { return (pid_t) call(UNIX64_SYS_GETPID); }
pid_t sys_getppid() { return (pid_t) call(UNIX64_SYS_GETPPID); }

int sys_execve(const char *path, char *const argv[], char *const envp[])
{
	return unix64_result_errno(call(UNIX64_SYS_EXECVE,
		(uintptr_t) path, (uintptr_t) argv, (uintptr_t) envp));
}
}
