#include "files64.h"
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

static int regular64(int fd, struct stat *info)
{
	if (fstat(fd, info) < 0) { return -1; }
	if (!S_ISREG(info->st_mode)) { errno = EINVAL; return -1; }
	return 0;
}

static int fail_close64(int fd, int error)
{
	(void) close(fd);
	errno = error;
	return -1;
}

static int snapshot64(int fd, unsigned char *bytes)
{
	struct stat before, after;
	unsigned char extra;
	size_t done = 0;

	if (regular64(fd, &before) < 0) { return -1; }
	if (before.st_size < 0 || before.st_size > NANO_FILE_LIMIT64) {
		errno = EFBIG;
		return -1;
	}
	size_t size = (size_t) before.st_size;

	while (done < size) {
		ssize_t n = read(fd, bytes + done, size - done);

		if (n < 0 && errno == EINTR) { continue; }
		if (n < 0) { return -1; }
		if (!n || (size_t) n > size - done) { errno = EIO; return -1; }
		done += (size_t) n;
	}
	ssize_t n;

	do { n = read(fd, &extra, 1); } while (n < 0 && errno == EINTR);
	if (n < 0 || fstat(fd, &after) < 0) { return -1; }
	if (n || before.st_size != after.st_size || before.st_ino != after.st_ino ||
		before.st_dev != after.st_dev || before.st_mtim.tv_sec != after.st_mtim.tv_sec ||
		before.st_mtim.tv_nsec != after.st_mtim.tv_nsec) {
		errno = EIO;
		return -1;
	}
	return (int) size;
}

FILE *nano_snapshot64(int fd)
{
	static unsigned char bytes[NANO_FILE_LIMIT64];
	int size = snapshot64(fd, bytes);

	if (size < 0) {
		fail_close64(fd, errno);
		return NULL;
	}
	if (close(fd) < 0) { return NULL; }
	return fmemopen(bytes, (size_t) size, "r");
}

int nano_overwrite64(const char *path, const void *bytes, size_t size)
{
	const unsigned char *data = bytes;
	struct stat info;
	size_t done = 0;

	if (size > NANO_FILE_LIMIT64) { errno = EFBIG; return -1; }
	if (!bytes && size) { errno = EINVAL; return -1; }
	/* Validate the opened object before truncation. Never send document
	 * bytes to a device that appeared after the filename prompt.
	 */
	int fd = open(path, O_WRONLY | O_CREAT, 0666);

	if (fd < 0) { return -1; }
	if (regular64(fd, &info) < 0 || ftruncate(fd, 0) < 0) {
		return fail_close64(fd, errno);
	}
	while (done < size) {
		ssize_t n = write(fd, data + done, size - done);

		if (n < 0 && errno == EINTR) { continue; }
		if (n < 0) { return fail_close64(fd, errno); }
		if (!n || (size_t) n > size - done) { return fail_close64(fd, EIO); }
		done += (size_t) n;
	}
	if (fsync(fd) < 0) { return fail_close64(fd, errno); }
	return close(fd);
}
