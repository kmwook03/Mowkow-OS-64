#ifndef MOWKOW64_PROCESS_MAP_FIXTURE64_H
#define MOWKOW64_PROCESS_MAP_FIXTURE64_H

/* Mappings of files, on a backend in memory. handle.cluster names the file. */
static struct {
	unsigned char data[5 * 4096];
	size_t size;
} disk64[2];
static int disk_reads64, disk_writes64, disk_syncs64, disk_error64;

static int64_t disk_io64(struct UNIX_FILE64 *file, void *input, const void *output,
	size_t size, int64_t offset)
{
	unsigned char *data = disk64[file->handle.cluster].data;
	size_t *end = &disk64[file->handle.cluster].size;

	/* Nothing changes between a transfer and its effect on the mappings. */
	assert(file_maps_mutex64.locked && !irq_off64);
	if (output != NULL) {
		disk_writes64++;
		if (disk_error64) { return disk_error64; }
		/* Short: the callers go on. */
		if (size > 3000) { size = 3000; }
		assert((size_t) offset + size <= sizeof(disk64[0].data));
		memcpy(data + offset, output, size);
		if ((size_t) offset + size > *end) { *end = (size_t) offset + size; }
		return (int64_t) size;
	}
	disk_reads64++;
	if ((size_t) offset >= *end) { return 0; }
	if (size > *end - (size_t) offset) { size = *end - (size_t) offset; }
	if (size > 3000) { size = 3000; }
	memcpy(input, data + offset, size);
	return (int64_t) size;
}
static int64_t disk_read_at64(struct UNIX_FILE64 *file, void *buffer, size_t size, int64_t offset)
{
	return disk_io64(file, buffer, NULL, size, offset);
}
static int64_t disk_write_at64(struct UNIX_FILE64 *file, const void *buffer, size_t size,
	int64_t offset)
{
	return disk_io64(file, NULL, buffer, size, offset);
}
static int64_t disk_read64(struct UNIX_FILE64 *file, void *buffer, size_t size)
{
	int64_t moved = disk_io64(file, buffer, NULL, size, file->offset);

	file->offset += moved;
	return moved;
}
static int64_t disk_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size)
{
	int64_t moved = disk_io64(file, NULL, buffer, size, file->offset);

	if (moved > 0) { file->offset += moved; }
	return moved;
}
static int64_t disk_seek64(struct UNIX_FILE64 *file, int64_t offset, int whence)
{
	assert(whence < 2);
	return file->offset = offset + (whence ? file->offset : 0);
}
static int disk_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info)
{
	*info = (struct FILE_INFO64) {
		.identity64 = 70 + file->handle.cluster,
		.size64 = (uint32_t) disk64[file->handle.cluster].size,
	};
	return 0;
}
static int disk_truncate64(struct UNIX_FILE64 *file, int64_t size)
{
	size_t *end = &disk64[file->handle.cluster].size;

	assert(file_maps_mutex64.locked);
	if ((size_t) size < *end) {
		memset(disk64[file->handle.cluster].data + size, 0, *end - (size_t) size);
	}
	*end = (size_t) size;
	return 0;
}
static int disk_sync64(struct UNIX_FILE64 *file) { (void) file; disk_syncs64++; return 0; }
static const struct PROCESS_FILE_OPS64 disk_ops64 = {
	.read = disk_read64, .write = disk_write64, .seek = disk_seek64, .stat = disk_stat64,
	.truncate = disk_truncate64, .sync = disk_sync64, .read_at = disk_read_at64,
	.write_at = disk_write_at64,
};

static struct PROCESS64_FILE *disk_open64(struct PROCESS64 *process, int fd, uint32_t name,
	unsigned int access)
{
	install_file_fixture64(process, fd, 0, 0);
	process->files[fd].shared->ops = &disk_ops64;
	process->files[fd].shared->handle.cluster = name;
	process->files[fd].shared->flags = access;
	return &process->files[fd];
}

static int64_t map64(struct PROCESS64 *process, uint64_t size, uint64_t protection,
	uint64_t flags, int fd, uint64_t offset)
{
	return unix_mmap64(process, 0, size, protection, flags, (uint64_t) fd, offset);
}

static int peek64(uint64_t address)
{
	unsigned char byte;
	int status = copy_from_user64(&byte, (const void *) address, 1);

	return status != 0 ? status : byte;
}
static void poke64(uint64_t address, unsigned char byte)
{
	assert(copy_to_user64((void *) address, &byte, 1) == 0);
}

#define SHARED64 UNIX64_MAP_SHARED
#define PRIVATE64 UNIX64_MAP_PRIVATE

static void map_refusals64(struct PROCESS64 *process)
{
	const uint64_t rx = UNIX64_PROT_READ | UNIX64_PROT_EXEC;
	int64_t at;

	assert(map64(process, 1, RW64, PRIVATE64, 9, 0) == -9);
	assert(map64(process, 1, RW64, PRIVATE64, 6, 0) == -13);
	assert(map64(process, 1, RW64, SHARED64, 5, 0) == -13);
	assert(map64(process, 1, RW64, SHARED64, 4, 1) == -22);
	assert(map64(process, 4096, RW64, SHARED64, 4, INT64_MAX - 4095) == -75);
	assert(map64(process, 8192, RW64, SHARED64, 4, 4096) == -6);
	assert(map64(process, 1, RW64, PRIVATE64, 4, 8192) == -6);
	assert(map64(process, 4096, rx, SHARED64, 4, 0) == -22);
	process->files[4].shared->ops = &console_ops64;
	assert(map64(process, 1, RW64, SHARED64, 4, 0) == -19);
	process->files[4].shared->ops = &disk_ops64;
	assert(file_maps_used64 == 0);
	/* A file open for reading only never becomes writable through a mapping. */
	at = map64(process, 4096, UNIX64_PROT_READ, SHARED64, 5, 0);
	assert(at > 0 && peek64((uint64_t) at) == 'a');
	assert(unix_mprotect64(process, (uint64_t) at, 4096, RW64) == -13);
	assert(unix_mprotect64(process, (uint64_t) at, 4096, 0) == 0);
	assert(unix_munmap64(process, (uint64_t) at, 4096) == 0 && disk_writes64 == 0);
	/* Its private copy is another matter. */
	at = map64(process, 4096, RW64, PRIVATE64, 5, 4096);
	poke64((uint64_t) at, 'P');
	assert(peek64((uint64_t) at + 1) == 'b' && peek64((uint64_t) at + 904) == 0);
	assert(unix_msync64(process, (uint64_t) at, 4096, UNIX64_MS_SYNC) == 0);
	assert(unix_munmap64(process, (uint64_t) at, 4096) == 0);
	assert(disk64[0].data[4096] == 'b' && disk_writes64 == 0 && file_maps_used64 == 0);
}

static void map_coherence64(struct PROCESS64 *process)
{
	struct PROCESS64_FILE *file = &process->files[4];
	uint64_t at = (uint64_t) map64(process, 4096, UNIX64_PROT_READ, SHARED64, 5, 0);
	uint64_t second = (uint64_t) map64(process, 1, RW64, SHARED64, 4, 4096);
	uint64_t whole = (uint64_t) map64(process, 5000, RW64, SHARED64, 4, 0);
	char text[8];

	assert(file_maps_used64 == 1 && at != second && second != whole);
	poke64(whole + 7, 'M'); poke64(second + 10, 'N');
	assert(peek64(at + 7) == 'M' && peek64(whole + 4096 + 10) == 'N');
	/* Not in the file yet, but in what everyone reads. */
	assert(disk64[0].data[7] == 'a' && process_file_pread64(file, text, 3, 6) == 3);
	assert(memcmp(text, "aMa", 3) == 0);
	assert(process_file_seek64(file, 5, 0) == 5 && process_file_read64(file, text, 3) == 3);
	assert(memcmp(text, "aaM", 3) == 0 && process_file_write64(file, "W", 1) == 1);
	assert(process_file_pwrite64(file, "X", 1, 4100) == 1);
	assert(peek64(at + 8) == 'W' && peek64(second + 4) == 'X');
	/* Beyond the end is no part of the file, and zero once it is. */
	poke64(second + 1000, 'Z');
	assert(process_file_pread64(file, text, 1, 5096) == 0);
	assert(process_file_pwrite64(file, "E", 1, 5100) == 1);
	assert(peek64(second + 1000) == 0 && peek64(second + 1004) == 'E');
	poke64(second + 2000, 'Z');
	assert(process_file_truncate64(file, 4106) == 0 && peek64(second + 10) == 0);
	assert(process_file_truncate64(file, 8192) == 0 && peek64(second + 2000) == 0);
	assert(peek64(second + 9) == 'b');
	/* A file that grew maps no further than it is mapped. */
	assert(process_file_pwrite64(file, "F", 1, 8192) == 1);
	assert(map64(process, 4096, RW64, SHARED64, 4, 8192) == -12);
	assert(process_file_truncate64(file, 5000) == 0);
	/* Only the page that differs is written. */
	poke64(second + 20, 'S');
	disk_writes64 = 0;
	assert(unix_msync64(process, second, 4096, UNIX64_MS_ASYNC) == 0);
	assert(disk_writes64 == 1 && disk64[0].data[4096 + 20] == 'S' && disk64[0].data[7] == 'a');
	assert(disk_syncs64 == 0 && disk64[0].size == 5000);
	assert(unix_msync64(process, whole, 5000, UNIX64_MS_SYNC | UNIX64_MS_INVALIDATE) == 0);
	assert(disk_writes64 == 3 && disk64[0].data[7] == 'M' && disk_syncs64 == 1);
	assert(unix_msync64(process, whole, 5000, 0) == -22);
	assert(unix_msync64(process, whole, 5000, 5) == -22);
	assert(unix_msync64(process, whole, 5000, 9) == -22);
	assert(unix_msync64(process, whole + 1, 5000, 1) == -22);
	assert(unix_munmap64(process, whole + 4096, 4096) == 0);
	assert(unix_msync64(process, whole, 8192, UNIX64_MS_SYNC) == -12);
	poke64(whole + 1, 'Y');
	assert(process_file_sync64(file) == 0 && disk64[0].data[1] == 'Y');
	assert(unix_munmap64(process, at, 4096) == 0 && unix_munmap64(process, second, 4096) == 0);
	assert(file_maps_used64 == 1);
	/* The descriptor may be long gone. */
	poke64(whole + 2, 'L');
	assert(process_fd_close64(process, 4) == 0 && process_fd_close64(process, 5) == 0);
	assert(unix_munmap64(process, whole, 4096) == 0);
	assert(file_maps_used64 == 0 && disk64[0].data[2] == 'L');
}

/* What cannot be written is not lost, nor is it when the memory is short. */
static void map_failures64(struct PROCESS64 *process)
{
	uint64_t at, other;

	(void) disk_open64(process, 4, 0, PROCESS_FILE_READ64 | PROCESS_FILE_WRITE64);
	(void) disk_open64(process, 5, 1, PROCESS_FILE_READ64 | PROCESS_FILE_WRITE64);
	disk64[1].size = 4096;
	at = (uint64_t) map64(process, 4096, RW64, SHARED64, 4, 0);
	poke64(at, 'K');
	disk_error64 = -5;
	assert(unix_msync64(process, at, 4096, UNIX64_MS_ASYNC) == -5);
	assert(process_file_sync64(&process->files[4]) == -5);
	assert(unix_munmap64(process, at, 4096) == 0);
	assert(file_maps_used64 == 1 && disk64[0].data[0] == 'a');
	at = (uint64_t) map64(process, 4096, UNIX64_PROT_READ, SHARED64, 4, 0);
	assert(peek64(at) == 'K');
	other = (uint64_t) map64(process, 4096, RW64, SHARED64, 5, 0);
	assert(file_maps_used64 == 2 && peek64(other) == 0);
	assert(unix_munmap64(process, at, 4096) == 0 && file_maps_used64 == 2);
	/* A later clean mapping cannot hide the retained backing's failure. */
	assert(file_map_flush64() == -5 && !file_maps_mutex64.locked);
	assert(file_maps_used64 == 2 && disk64[0].data[0] == 'a');
	disk_error64 = 0;
	assert(file_map_flush64() == 0 && disk64[0].data[0] == 'K');
	assert(unix_munmap64(process, other, 4096) == 0);
	assert(file_maps_used64 == 0 && disk64[0].data[0] == 'K');
	alloc_fail64 = (int) alloc_calls64;
	assert(map64(process, 4096, RW64, SHARED64, 4, 0) == -12);
	alloc_fail64 = -1;
	assert(file_maps_used64 == 0);
	/* The last user is the image: exec and exit write back too. */
	at = (uint64_t) map64(process, 4096, RW64, SHARED64, 4, 0);
	poke64(at + 3, 'Q');
	assert(file_map_flush64() == 0);
	assert(disk64[0].data[3] == 'Q');
	poke64(at + 4, 'R');
	unix_fixture64(); assert(exec_fixture64(process) == 0);
	assert(file_maps_used64 == 0 && disk64[0].data[4] == 'R');
}

static void file_maps_test64(struct PROCESS64 *process)
{
	memset(disk64[0].data, 'a', 4096);
	memset(disk64[0].data + 4096, 'b', 904);
	disk64[0].size = 5000;
	(void) disk_open64(process, 4, 0, PROCESS_FILE_READ64 | PROCESS_FILE_WRITE64);
	(void) disk_open64(process, 5, 0, PROCESS_FILE_READ64);
	(void) disk_open64(process, 6, 0, PROCESS_FILE_WRITE64);
	map_refusals64(process);
	map_coherence64(process);
	map_failures64(process);
	assert(!file_maps_mutex64.locked && !process->memory->mm_mutex.locked);
}

#endif
