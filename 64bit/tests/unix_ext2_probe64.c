/* ext2 across reboots and device faults, one mode per run; raw syscalls, no
 * libc. tools/ext2_regression64.py boots, injects the faults and checks the disk.
 */
#include <mowkow/syscall64.h>
#include <stddef.h>
#include <stdint.h>

void exec_probe_entry64(uintptr_t argument, char **legacy_argv);

static int64_t call64(uint64_t number, uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d)
{
	return unix64_syscall6(number, a, b, c, d, 0, 0);
}

static void message64(const char *text)
{
	size_t size = 0;

	while (text[size] != 0) { size++; }
#ifdef EXEC_LAUNCHER64
	(void) call64(2, 1, (uintptr_t) text, size, 0);
#else
	(void) call64(UNIX64_SYS_WRITE, 1, (uintptr_t) text, size, 0);
#endif
}

#ifdef EXEC_LAUNCHER64
void exec_probe_entry64(uintptr_t argument, char **legacy_argv)
{
	char *args[] = {"ioprobe", argument > 1 ? legacy_argv[1] : "", NULL};
	char *env[] = {NULL};

	(void) call64(UNIX64_SYS_EXECVE, (uintptr_t) "/boot/ioprobe", (uintptr_t) args,
		(uintptr_t) env, 0);
	message64("ext2: FAIL launcher\n");
	(void) call64(1, 1, 0, 0, 0);
	__builtin_trap();
}
#else
#define BLOCK64 4096
/* 12 direct and 28 indirect blocks, then one behind the double indirect. */
#define DENSE64 40
#define FAR64 1500
#define NEW64 (UNIX64_OPEN_RDWR | UNIX64_OPEN_CREAT | UNIX64_OPEN_EXCL)

static unsigned char block64[BLOCK64];
/* What STAT reports before the reboot must be what it reports after. */
static const char *const names64[] = {
	"/keep", "/keep/big", "/keep/한글 이름.txt", "/keep/link", "/keep/moved",
	"/keep/moved/in", "/keep/cut", "/keep/seed",
};
#define NAMES64 (sizeof(names64) / sizeof(names64[0]))
static struct UNIX_STAT64 stats64[NAMES64], saved64[NAMES64];

static void stop64(int status)
{
	(void) call64(UNIX64_SYS_EXIT, (uintptr_t) status, 0, 0, 0);
	__builtin_trap();
}

static void require64(int64_t actual, int64_t expected, unsigned int line)
{
	char text[] = "ext2: FAIL line 0000 result -0000\n";
	uint64_t value = (uint64_t) (actual < 0 ? -actual : actual);

	if (actual == expected) { return; }
	for (int i = 0; i < 4; i++) {
		text[19 - i] = (char) ('0' + line % 10);
		text[32 - i] = (char) ('0' + value % 10);
		line /= 10;
		value /= 10;
	}
	text[28] = actual < 0 ? '-' : '+';
	message64(text);
	stop64(1);
}
#define EXPECT64(actual, expected) require64((int64_t) (actual), (expected), __LINE__)

static int64_t open64(const char *path, unsigned int flags)
{
	return call64(UNIX64_SYS_OPEN, (uintptr_t) path, flags, 0, 0);
}

static int64_t path64(uint64_t number, const char *path, const char *target)
{
	return call64(number, (uintptr_t) path, (uintptr_t) target, 0, 0);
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

static void write_tree64(void)
{
	int64_t fd;

	EXPECT64(path64(UNIX64_SYS_MKDIR, "/keep", NULL), 0);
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
	EXPECT64(path64(UNIX64_SYS_MKDIR, "/old", NULL), 0);
	create64("/old/in", "in\n", 3);
	EXPECT64(path64(UNIX64_SYS_RENAME, "/old", "/keep/moved"), 0);
	/* Shrink into a block, then grow: the tail must read as zeros. */
	create64("/keep/cut", (const char *) block64, BLOCK64);
	EXPECT64(call64(UNIX64_SYS_TRUNCATE, (uintptr_t) "/keep/cut", 100, 0, 0), 0);
	EXPECT64(call64(UNIX64_SYS_TRUNCATE, (uintptr_t) "/keep/cut", 6000, 0, 0), 0);
	/* Replace a file the image shipped. */
	create64("/seed.new", "new seed\n", 9);
	EXPECT64(path64(UNIX64_SYS_RENAME, "/seed.new", "/seed"), 0);
	EXPECT64(path64(UNIX64_SYS_RENAME, "/seed", "/keep/seed"), 0);
	create64("/keep/gone", "gone", 4);
	EXPECT64(path64(UNIX64_SYS_UNLINK, "/keep/gone", NULL), 0);
	EXPECT64(path64(UNIX64_SYS_MKDIR, "/keep/gonedir", NULL), 0);
	EXPECT64(path64(UNIX64_SYS_RMDIR, "/keep/gonedir", NULL), 0);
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
	EXPECT64(path64(UNIX64_SYS_MKDIR, "/fault", NULL), error);
	EXPECT64(path64(UNIX64_SYS_UNLINK, "/keep/link", NULL), error);
	EXPECT64(path64(UNIX64_SYS_RENAME, "/keep/link", "/fault"), error);
	EXPECT64(call64(UNIX64_SYS_TRUNCATE, (uintptr_t) "/keep/cut", 0, 0, 0), error);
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
	message64("ext2: PASS ");
	message64(mode);
	message64("\n");
	stop64(0);
}
#endif
