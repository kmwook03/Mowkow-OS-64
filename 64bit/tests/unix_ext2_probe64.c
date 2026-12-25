/* ext2 across reboots and device faults, one mode per run; raw syscalls, no
 * libc. tools/ext2_regression64.py boots, injects the faults and checks the disk.
 */
#define PROBE64 "ext2"
#include "unix_probe64.h"

#ifndef EXEC_LAUNCHER64
#define BLOCK64 4096
/* 12 direct and 28 indirect blocks, then one behind the double indirect. */
#define DENSE64 40
#define FAR64 1500
#define NEW64 (UNIX64_OPEN_RDWR | UNIX64_OPEN_CREAT | UNIX64_OPEN_EXCL)

static unsigned char block64[BLOCK64];
/* What STAT reports before the reboot must be what it reports after. */
static const char *const names64[] = {
	"/keep", "/keep/big", "/keep/한글 이름.txt", "/keep/link", "/keep/moved",
	"/keep/moved/in", "/keep/cut", "/keep/seed", "/keep/mapped",
};
#define NAMES64 (sizeof(names64) / sizeof(names64[0]))
static struct UNIX_STAT64 stats64[NAMES64], saved64[NAMES64];

static int64_t open64(const char *path, unsigned int flags)
{
	return call64(UNIX64_SYS_OPEN, (uintptr_t) path, flags, 0, 0);
}

static int64_t path64(uint64_t number, const char *path, const char *target)
{
	return call64(number, (uintptr_t) path, (uintptr_t) target, 0, 0);
}

static int64_t mkdir64(const char *path)
{
	return call64(UNIX64_SYS_MKDIR, (uintptr_t) path, 0777, 0, 0);
}

static int64_t pio64(uint64_t number, int64_t fd, void *buffer, size_t size, int64_t offset)
{
	return call64(number, (uintptr_t) fd, (uintptr_t) buffer, size, (uintptr_t) offset);
}

static int64_t close64(int64_t fd) { return call64(UNIX64_SYS_CLOSE, (uintptr_t) fd, 0, 0, 0); }
static int64_t fsync64(int64_t fd) { return call64(UNIX64_SYS_FSYNC, (uintptr_t) fd, 0, 0, 0); }

/* The runner computes the same bytes. */
static unsigned char pattern64(uint32_t index, uint32_t i)
{
	return (unsigned char) (index * 7 + i + i / 256);
}

static void create64(const char *path, const char *text, size_t size)
{
	int64_t fd = open64(path, NEW64);

	EXPECT64(fd >= 3, 1);
	EXPECT64(pio64(UNIX64_SYS_PWRITE, fd, (void *) text, size, 0), (int64_t) size);
	EXPECT64(close64(fd), 0);
}

static void stat_all64(void)
{
	for (size_t i = 0; i < NAMES64; i++) {
		EXPECT64(path64(UNIX64_SYS_STAT, names64[i], (const char *) &stats64[i]), 0);
	}
}

static int same64(const char *a, const char *b)
{
	while (*a && *a == *b) { a++; b++; }
	return *a == *b;
}

static int64_t next64(int64_t fd, struct UNIX_DIRENT64 *entry)
{
	return call64(UNIX64_SYS_READDIR, (uintptr_t) fd, (uintptr_t) entry, 0, 0);
}

static void directory64(const char *path, const char *name, uint32_t type)
{
	struct UNIX_DIRENT64 entry;
	struct UNIX_STAT64 info;
	int64_t fd = open64(path, UNIX64_OPEN_DIRECTORY);
	int64_t copy, pid, result;
	int32_t status;
	int found = 0;

	EXPECT64(fd >= 3, 1);
	EXPECT64(call64(UNIX64_SYS_FSTAT, fd, (uintptr_t) &info, 0, 0), 0);
	EXPECT64(info.mode & UNIX64_S_IFMT, UNIX64_S_IFDIR);
	EXPECT64(call64(UNIX64_SYS_READ, fd, (uintptr_t) block64, 1, 0), -21);
	EXPECT64(next64(fd, NULL), -14);
	EXPECT64(next64(fd, &entry), 1);
	EXPECT64(same64(entry.name, "."), 1);
	EXPECT64(entry.inode, (int64_t) info.inode);
	copy = call64(UNIX64_SYS_FCNTL, fd, UNIX64_F_DUPFD, 0, 0);
	EXPECT64(copy > fd, 1);
	pid = call64(UNIX64_SYS_FORK, 0, 0, 0, 0);
	EXPECT64(pid >= 0, 1);
	if (pid == 0) {
		EXPECT64(next64(copy, &entry), 1);
		EXPECT64(same64(entry.name, ".."), 1);
		stop64(0);
	}
	EXPECT64(call64(UNIX64_SYS_WAITPID, pid, (uintptr_t) &status, 0, 0), pid);
	EXPECT64(status, 0);
	EXPECT64(close64(fd), 0);
	EXPECT64(next64(fd, &entry), -9);
	for (int i = 0; i < 128; i++) {
		result = next64(copy, &entry);
		if (result == 0) { break; }
		EXPECT64(result, 1);
		EXPECT64(same64(entry.name, ".") || same64(entry.name, ".."), 0);
		EXPECT64(entry.reserved, 0);
		if (same64(entry.name, name)) {
			EXPECT64(entry.type, type);
			found++;
		}
	}
	EXPECT64(found, 1);
	EXPECT64(next64(copy, &entry), 0);
	EXPECT64(call64(UNIX64_SYS_SEEK, copy, 0, 0, 0), 0);
	EXPECT64(next64(copy, &entry), 1);
	EXPECT64(same64(entry.name, "."), 1);
	EXPECT64(close64(copy), 0);
}

static void write_tree64(void)
{
	int64_t fd;

	EXPECT64(mkdir64("/keep"), 0);
	fd = open64("/keep/big", NEW64);
	EXPECT64(fd >= 3, 1);
	for (uint32_t index = 0; index <= DENSE64; index++) {
		uint32_t at = index < DENSE64 ? index : FAR64;

		for (uint32_t i = 0; i < BLOCK64; i++) { block64[i] = pattern64(at, i); }
		EXPECT64(pio64(UNIX64_SYS_PWRITE, fd, block64, BLOCK64, (int64_t) at * BLOCK64), BLOCK64);
	}
	EXPECT64(close64(fd), 0);
	create64("/keep/한글 이름.txt", "내용\n", 7);
	EXPECT64(path64(UNIX64_SYS_LINK, "/keep/한글 이름.txt", "/keep/link"), 0);
	EXPECT64(mkdir64("/old"), 0);
	create64("/old/in", "in\n", 3);
	EXPECT64(path64(UNIX64_SYS_RENAME, "/old", "/keep/moved"), 0);
	/* Shrink into a block, then grow: the tail must read as zeros. */
	create64("/keep/cut", (const char *) block64, BLOCK64);
	EXPECT64(call64(UNIX64_SYS_TRUNCATE, (uintptr_t) "/keep/cut", 100, 0, 0), 0);
	EXPECT64(call64(UNIX64_SYS_TRUNCATE, (uintptr_t) "/keep/cut", 6000, 0, 0), 0);
	/* IDs of more than 16 bits. */
	EXPECT64(call64(UNIX64_SYS_CHOWN, (uintptr_t) "/keep/cut", 70001, 80000, 0), 0);
	EXPECT64(call64(UNIX64_SYS_CHMOD, (uintptr_t) "/keep/cut", 01751, 0, 0), 0);
	/* Replace a file the image shipped. */
	create64("/seed.new", "new seed\n", 9);
	EXPECT64(path64(UNIX64_SYS_RENAME, "/seed.new", "/seed"), 0);
	EXPECT64(path64(UNIX64_SYS_RENAME, "/seed", "/keep/seed"), 0);
	create64("/keep/gone", "gone", 4);
	EXPECT64(path64(UNIX64_SYS_UNLINK, "/keep/gone", NULL), 0);
	EXPECT64(mkdir64("/keep/gonedir"), 0);
	EXPECT64(path64(UNIX64_SYS_RMDIR, "/keep/gonedir", NULL), 0);
	/* Written through a mapping that only the exit of this process ends. */
	create64("/keep/mapped", (const char *) block64, 9);
	fd = open64("/keep/mapped", UNIX64_OPEN_RDWR);
	EXPECT64(pio64(UNIX64_SYS_PWRITE, fd, "x", 1, 3 * BLOCK64 - 11), 1);
	int64_t map = unix64_syscall6(UNIX64_SYS_MMAP, 0, 2 * BLOCK64,
		UNIX64_PROT_READ | UNIX64_PROT_WRITE, UNIX64_MAP_SHARED, (uintptr_t) fd, BLOCK64);
	EXPECT64(map > 0 && map % BLOCK64 == 0, 1);
	EXPECT64(close64(fd), 0);
	for (uint32_t i = 0; i < BLOCK64; i++) {
		((unsigned char *) map)[BLOCK64 + i] = pattern64(DENSE64, i);
	}
	stat_all64();
	create64("/stats", (const char *) stats64, sizeof(stats64));
	fd = open64("/stats", 0);
	EXPECT64(fsync64(fd), 0);
	EXPECT64(close64(fd), 0);
}

/* `read_only` drops the write bits STAT reports. */
static void verify_tree64(int read_only)
{
	static const char *const absent[] = {
		"/old", "/seed", "/seed.new", "/keep/gone", "/keep/gonedir", "/fault",
	};
	int64_t fd = open64("/keep/big", 0);

	EXPECT64(fd >= 3, 1);
	for (uint32_t index = 0; index <= FAR64; index++) {
		/* A sample of the hole: its ends and every 64th block. */
		if (index > DENSE64 && index < FAR64 - 1 && index % 64 != 0) { continue; }
		EXPECT64(pio64(UNIX64_SYS_PREAD, fd, block64, BLOCK64, (int64_t) index * BLOCK64), BLOCK64);
		for (uint32_t i = 0; i < BLOCK64; i++) {
			unsigned char expected = index < DENSE64 || index == FAR64 ? pattern64(index, i) : 0;

			if (block64[i] != expected) { EXPECT64(index, -1); }
		}
	}
	EXPECT64(pio64(UNIX64_SYS_PREAD, fd, block64, 1, (int64_t) (FAR64 + 1) * BLOCK64), 0);
	EXPECT64(close64(fd), 0);
	fd = open64("/keep/cut", 0);
	EXPECT64(pio64(UNIX64_SYS_PREAD, fd, block64, BLOCK64, 0), BLOCK64);
	for (uint32_t i = 0; i < BLOCK64; i++) {
		if (block64[i] != (i < 100 ? pattern64(FAR64, i) : 0)) { EXPECT64(i, -1); }
	}
	EXPECT64(close64(fd), 0);
	fd = open64("/keep/link", 0);
	EXPECT64(pio64(UNIX64_SYS_PREAD, fd, block64, BLOCK64, 0), 7);
	for (int i = 0; i < 7; i++) { EXPECT64(block64[i], (unsigned char) "내용\n"[i]); }
	EXPECT64(close64(fd), 0);
	fd = open64("/stats", 0);
	EXPECT64(pio64(UNIX64_SYS_PREAD, fd, saved64, sizeof(saved64), 0), sizeof(saved64));
	EXPECT64(close64(fd), 0);
	stat_all64();
	for (size_t i = 0; i < NAMES64; i++) {
		EXPECT64(stats64[i].inode, (int64_t) saved64[i].inode);
		EXPECT64(stats64[i].size, saved64[i].size);
		EXPECT64(stats64[i].blocks, saved64[i].blocks);
		EXPECT64(stats64[i].uid, saved64[i].uid);
		EXPECT64(stats64[i].gid, saved64[i].gid);
		/* /keep/cut; a mapping and a fault test write to others later. */
		if (i == NAMES64 - 3) {
			EXPECT64(stats64[i].modify_time.seconds, saved64[i].modify_time.seconds);
		}
		EXPECT64(stats64[i].mode, saved64[i].mode & ~(read_only ? 0222U : 0U));
	}
	EXPECT64(stats64[2].inode, (int64_t) stats64[3].inode);
	for (size_t i = 0; i < sizeof(absent) / sizeof(absent[0]); i++) {
		EXPECT64(path64(UNIX64_SYS_STAT, absent[i], (const char *) &stats64[0]), -2);
	}
}

/* Every change on a volume that takes no writes is `error`. */
static void refuse_writes64(int error)
{
	int64_t fd;

	EXPECT64(open64("/fault", NEW64), error);
	EXPECT64(open64("/keep/big", UNIX64_OPEN_RDWR), error);
	EXPECT64(mkdir64("/fault"), error);
	EXPECT64(path64(UNIX64_SYS_UNLINK, "/keep/link", NULL), error);
	EXPECT64(path64(UNIX64_SYS_RENAME, "/keep/link", "/fault"), error);
	EXPECT64(call64(UNIX64_SYS_TRUNCATE, (uintptr_t) "/keep/cut", 0, 0, 0), error);
	EXPECT64(call64(UNIX64_SYS_CHMOD, (uintptr_t) "/keep/cut", 0, 0, 0), error);
	EXPECT64(call64(UNIX64_SYS_CHOWN, (uintptr_t) "/keep/cut", 0, 0, 0), error);
	/* fsync promises nothing is lost: true of a read-only mount only. */
	fd = open64("/keep/big", 0);
	EXPECT64(fd >= 3, 1);
	EXPECT64(fsync64(fd), error == -30 ? 0 : error);
	EXPECT64(close64(fd), 0);
}

void exec_probe_entry64(uintptr_t argument, char **legacy_argv)
{
	uint64_t *stack = (void *) argument;
	const char *mode = ((char **) (stack + 1))[1];
	int64_t fd;

	(void) legacy_argv;
	EXPECT64(stack[0], 2);
	switch (mode[0]) {
	case 'c': /* create */
		write_tree64();
		EXPECT64(open64("/keep/big", UNIX64_OPEN_DIRECTORY), -20);
		EXPECT64(open64("/keep", UNIX64_OPEN_DIRECTORY | UNIX64_OPEN_RDWR), -21);
		fd = open64("/keep/big", 0);
		EXPECT64(next64(fd, NULL), -20);
		EXPECT64(close64(fd), 0);
		create64("/tmp/임시", "", 0);
		directory64("/tmp", "임시", UNIX64_S_IFREG);
		directory64("/dev", "pts", UNIX64_S_IFDIR);
		directory64("/boot", "ioprobe", UNIX64_S_IFREG);
		directory64("/keep", "한글 이름.txt", UNIX64_S_IFREG);
		break;
	case 'v': /* verify a read-write volume */
		verify_tree64(0);
		break;
	case 'r': /* read fault under the first block of /keep/big */
		fd = open64("/keep/big", 0);
		EXPECT64(pio64(UNIX64_SYS_PREAD, fd, block64, BLOCK64, 0), -5);
		/* The device answers the next command. */
		EXPECT64(pio64(UNIX64_SYS_PREAD, fd, block64, BLOCK64, BLOCK64), BLOCK64);
		EXPECT64(block64[0], pattern64(1, 0));
		break;
	case 'w': /* write fault there: the volume stops taking writes */
		fd = open64("/keep/big", UNIX64_OPEN_RDWR);
		EXPECT64(fd >= 3, 1);
		EXPECT64(pio64(UNIX64_SYS_PWRITE, fd, block64, 1, 0), -5);
		EXPECT64(pio64(UNIX64_SYS_PWRITE, fd, block64, 1, BLOCK64), -5);
		EXPECT64(fsync64(fd), -5);
		verify_tree64(1);
		break;
	case 'f': /* flush fault: written data may be lost, so the same */
		fd = open64("/keep/big", UNIX64_OPEN_RDWR);
		EXPECT64(pio64(UNIX64_SYS_PREAD, fd, block64, 1, 0), 1);
		/* The ATA driver flushes each sector, so there the write reports it. */
		if (pio64(UNIX64_SYS_PWRITE, fd, block64, 1, 0) != 1) {
			EXPECT64(pio64(UNIX64_SYS_PWRITE, fd, block64, 1, 0), -5);
		}
		EXPECT64(fsync64(fd), -5);
		EXPECT64(pio64(UNIX64_SYS_PWRITE, fd, block64, 1, 0), -5);
		break;
	case 's': /* stopped by an earlier fault */
		refuse_writes64(-5);
		verify_tree64(1);
		break;
	case 'o': /* mounted read-only for lack of a clean unmount */
		refuse_writes64(-30);
		verify_tree64(1);
		break;
	default:
		EXPECT64(mode[0], 0);
	}
	pass64(mode);
}
#endif
