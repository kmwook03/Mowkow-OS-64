#include "files64.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>

enum fault64 { NONE64, EARLY64, ZERO64, FULL64, SYNC64, CLOSE64 };
static enum fault64 fault;
static int writes, syncs, closes;

ssize_t __real_read(int fd, void *data, size_t size);
ssize_t __real_write(int fd, const void *data, size_t size);
int __real_close(int fd);

ssize_t __wrap_read(int fd, void *data, size_t size)
{
	if (fault == EARLY64) { return 0; }
	return __real_read(fd, data, size > 2 ? 2 : size);
}

ssize_t __wrap_write(int fd, const void *data, size_t size)
{
	writes++;
	if (writes == 1) { errno = EINTR; return -1; }
	if (fault == ZERO64) { return 0; }
	if (fault == FULL64 && writes == 3) { errno = ENOSPC; return -1; }
	return __real_write(fd, data, size > 3 ? 3 : size);
}

int __wrap_fsync(int fd)
{
	assert(fd >= 0);
	syncs++;
	if (fault == SYNC64) { errno = EIO; return -1; }
	return 0;
}

int __wrap_close(int fd)
{
	closes++;
	assert(__real_close(fd) == 0);
	if (fault == CLOSE64) { errno = EIO; return -1; }
	return 0;
}

int main(void)
{
	static const char text[] = "한글\0\r\n";
	const size_t size = sizeof(text) - 1;
	char buffer[sizeof(text)];

	for (fault = NONE64; fault <= CLOSE64; fault++) {
		writes = syncs = closes = 0;
		int result = nano_overwrite64("글", text, size);

		assert(closes == 1);
		if (fault == FULL64 || fault == ZERO64) {
			assert(result < 0 && errno == (fault == FULL64 ? ENOSPC : EIO));
			assert(!syncs);
			continue;
		}
		assert(syncs == 1 && writes == 4);
		if (fault == SYNC64 || fault == CLOSE64) {
			assert(result < 0 && errno == EIO);
			continue;
		}
		assert(result == 0);
		assert(nano_overwrite64("글", text, NANO_FILE_LIMIT64 + 1) < 0 && errno == EFBIG);
		FILE *file = nano_snapshot64(open("글", O_RDONLY));

		assert(closes == 2);
		if (fault == EARLY64) { assert(!file && errno == EIO); continue; }
		assert(file && fread(buffer, 1, sizeof(buffer), file) == size);
		assert(!memcmp(buffer, text, size) && feof(file) && fclose(file) == 0);
	}
	fault = NONE64;
	assert(nano_overwrite64("글", NULL, 0) == 0);
	FILE *file = nano_snapshot64(open("글", O_RDONLY));

	assert(file && getc(file) == EOF && !ferror(file) && fclose(file) == 0);
	assert(nano_overwrite64("/dev/null", text, size) == -1 && errno == EINVAL);
	return 0;
}
