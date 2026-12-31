/* ext2_64.c over a real mke2fs image: ext2_64_host IMAGE CASE.
 * CASE is valid, exec, readonly, write, names, owners, fail=<write number>,
 * namefail=<write number>, or "<step>=<errno>" with step mount, lookup,
 * read, open, alloc, create or truncate. The image is written back so
 * test_ext2_64.py can run e2fsck and debugfs on the result.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <block64.h>
#include <fd64.h>
#include <memory64.h>
#include <mutex64.h>
#include <process_file64.h>
#include <vfs64.h>

#include "vfs_user64.h"

#define CHECK64(condition) do { \
	if (!(condition)) { \
		fprintf(stderr, "ext2 check failed at line %d\n", __LINE__); \
		return 1; \
	} \
} while (0)

static int irq_depth64, locked64;
static uint8_t *media64;
static uint64_t sectors64;
/* Writes so far, the one to fail (-1: none), and device flushes. */
static int reads64, fail_read64 = -1;
static int writes64, fail_write64 = -1, flushes64, fail_flush64;

struct MEMMAN64 memman64;
static int cache_enabled64;

uintptr_t memman64_alloc_4k(struct MEMMAN64 *man, size_t size)
{
	static _Alignas(4096) uint8_t pages[1024 * 1024];

	assert(man == &memman64 && locked64 && size <= sizeof(pages));
	return cache_enabled64 ? (uintptr_t) pages : 0;
}

uint64_t platform_irq_save64(void) { return (uint64_t) irq_depth64++; }
void platform_irq_restore64(uint64_t state) { assert((uint64_t) --irq_depth64 == state); }
int mutex64_lock(struct MUTEX64 *mutex)
{
	(void) mutex;
	assert(!locked64 && irq_depth64 == 0);
	locked64 = 1;
	return 0;
}
int mutex64_unlock(struct MUTEX64 *mutex)
{
	(void) mutex;
	assert(locked64);
	locked64 = 0;
	return 0;
}
/* The whole image is slice 1; slice 0 is FAT-typed and must be skipped. */
int block64_slice(unsigned int index, struct BLOCK64_SLICE *out)
{
	if (index == 0) { *out = (struct BLOCK64_SLICE) {64, 64, 0x0c}; return 0; }
	if (index != 1) { return -2; }
	*out = (struct BLOCK64_SLICE) {0, sectors64, 0x83};
	return 0;
}
int block64_slice_read(const struct BLOCK64_SLICE *slice, uint64_t lba, uint32_t count,
	void *dst)
{
	assert(slice->type == 0x83 && locked64);
	if (lba >= slice->count || count > slice->count - lba) { return -22; }
	if (reads64++ == fail_read64) { return -5; }
	memcpy(dst, media64 + lba * 512, (size_t) count * 512);
	return 0;
}
int block64_slice_write(const struct BLOCK64_SLICE *slice, uint64_t lba, uint32_t count,
	const void *src)
{
	assert(slice->type == 0x83 && locked64);
	if (lba >= slice->count || count > slice->count - lba) { return -22; }
	if (writes64++ == fail_write64) { return -5; }
	memcpy(media64 + lba * 512, src, (size_t) count * 512);
	return 0;
}
int block64_flush(void)
{
	assert(locked64);
	flushes64++;
	return fail_flush64 ? -5 : 0;
}

/* "/" is a fake tree with one directory, mnt. */
static struct VFS_MOUNT64 fake_mount64;
static int fake_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out);
static int fake_stat64(struct VFS_NODE64 *node, struct FILE_INFO64 *info)
{
	*info = (struct FILE_INFO64) {.identity64 = node->identity, .flags64 = FILE_DIRECTORY64};
	return 0;
}
static const struct VFS_NODE_OPS64 fake_ops64 = {.lookup = fake_lookup64, .stat = fake_stat64};
static struct VFS_NODE64 fake_root64 = {1, VFS_NODE_DIR64, 1, &fake_mount64, &fake_ops64};
static struct VFS_NODE64 fake_mnt64 = {1, VFS_NODE_DIR64, 2, &fake_mount64, &fake_ops64};

static int fake_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out)
{
	struct VFS_NODE64 *node = NULL;

	if (dir == &fake_mnt64 && strcmp(name, "..") == 0) { node = &fake_root64; }
	if (dir == &fake_root64 && strcmp(name, "mnt") == 0) { node = &fake_mnt64; }
	if (node == NULL) { return -2; }
	vfs_node_get64(node);
	*out = node;
	return 0;
}

static int open64(struct UNIX_FILE64 *file, const char *path, unsigned int flags)
{
	memset(file, 0, sizeof(*file));
	file->references = 1;
	file->flags = PROCESS_FILE_READ64;
	return vfs_open_path64(NULL, file, path, flags);
}

static int64_t stat_size64(const char *path, uint32_t *flags)
{
	struct FILE_INFO64 info;
	int status = vfs_stat_path64(NULL, path, &info, NULL);

	if (status != 0) { return status; }
	*flags = info.flags64;
	return info.size64;
}

/* test_ext2_64.py's tree: hello.txt, dir/note.txt, big.bin (70000 bytes of
 * i * 7), sparse.bin (8 MiB, "deep" at 6 MiB), link -> hello.txt.
 */
static int valid64(void)
{
	static uint8_t buffer[70000];
	struct UNIX_FILE64 file;
	struct VFS_NODE64 *cwd = NULL, *held[64];
	char cwd_path[VFS_PATH_MAX64] = "";
	uint32_t flags;

	/* A failed directory read must not populate the cache. Then the same
	 * listing and stat fit entirely in the warmed metadata working set.
	 */
	fail_read64 = reads64;
	CHECK64(stat_size64("/mnt/dir/note.txt", &flags) == -5);
	for (int pass = 0; pass < 2; pass++) {
		struct UNIX_DIRENT64 entry;
		int before = reads64;

		CHECK64(open64(&file, "/mnt/dir", FD64_OPEN_DIRECTORY64) == 0);
		file.offset = 2;
		CHECK64(file.ops->readdir(&file, &entry) == 1 && !strcmp(entry.name, "note.txt"));
		file.offset = entry.next;
		CHECK64(file.ops->readdir(&file, &entry) == 0);
		vfs_node_put64(file.node);
		CHECK64(stat_size64("/mnt/dir/note.txt", &flags) == 5);
		CHECK64(pass ? reads64 == before : reads64 > before);
	}
	CHECK64(stat_size64("/mnt", &flags) == 4096);
	CHECK64(flags == FILE_DIRECTORY64);
	CHECK64(open64(&file, "/mnt/hello.txt", 0) == 0 && file.node != NULL);
	CHECK64(file.ops->read(&file, buffer, 100) == 6 && memcmp(buffer, "hello\n", 6) == 0);
	CHECK64(file.ops->read(&file, buffer, 100) == 0 && file.ops->sync(&file) == 0);
	CHECK64(file.ops->seek(&file, -2, 2) == 4 && file.ops->read(&file, buffer, 9) == 2);
	CHECK64(file.ops->seek(&file, 100, 0) == 100 && file.ops->read(&file, buffer, 9) == 0);
	CHECK64(file.ops->seek(&file, -101, 1) == -22);
	vfs_node_put64(file.node);
	/* Nested names, ".." inside ext2 and out over the mount. */
	CHECK64(stat_size64("/mnt/dir/../dir/note.txt", &flags) == 5 && flags == 0);
	CHECK64(vfs_chdir64(&cwd, cwd_path, "/mnt/dir") == 0);
	CHECK64(strcmp(cwd_path, "/mnt/dir") == 0 && open64(&file, "/mnt/dir/note.txt", 0) == 0);
	CHECK64(file.ops->read_at(&file, buffer, 9, 1) == 4 && memcmp(buffer, "xt2\n", 4) == 0);
	vfs_node_put64(file.node);
	{
		struct FILE_INFO64 info;

		CHECK64(vfs_stat_path64(cwd, "../..", &info, NULL) == 0 && info.identity64 == 1);
		CHECK64(vfs_stat_path64(cwd, "..", &info, NULL) == 0 && info.identity64 == (1ULL << 62 | 2));
	}
	vfs_node_put64(cwd);
	/* Single indirect: every byte past the 12 direct blocks. */
	CHECK64(open64(&file, "/mnt/big.bin", 0) == 0);
	CHECK64(file.ops->read(&file, buffer, sizeof(buffer)) == 70000);
	for (uint32_t i = 0; i < 70000; i++) { CHECK64(buffer[i] == (uint8_t) (i * 7)); }
	vfs_node_put64(file.node);
	/* Double indirect and holes. */
	CHECK64(open64(&file, "/mnt/sparse.bin", 0) == 0);
	CHECK64(file.ops->seek(&file, 0, 2) == 8 << 20);
	CHECK64(file.ops->read_at(&file, buffer, 6, (6 << 20) - 1) == 6);
	CHECK64(memcmp(buffer, "\0deep\0", 6) == 0);
	CHECK64(file.ops->read_at(&file, buffer, 4096, 5 << 20) == 4096);
	for (uint32_t i = 0; i < 4096; i++) { CHECK64(buffer[i] == 0); }
	vfs_node_put64(file.node);
	/* Type errors. */
	CHECK64(open64(&file, "/mnt/hello.txt", FILE_WRITING64 | FILE_CREATE64 |
		FD64_OPEN_EXCL) == -17);
	CHECK64(open64(&file, "/mnt/missing", 0) == -2 && open64(&file, "/mnt/dir", 0) == -21);
	CHECK64(open64(&file, "/mnt/hello.txt", FILE_CREATE64) == -22 && file.node == NULL);
	CHECK64(open64(&file, "/mnt/hello.txt/", 0) == -20);
	CHECK64(stat_size64("/mnt/lost+found", &flags) > 0 && (flags & FILE_DIRECTORY64));
	CHECK64(stat_size64("/mnt/link", &flags) == -95 && stat_size64("/mnt/HELLO.TXT", &flags) == -2);
	/* The node pool runs out as ENFILE and comes back. */
	{
		struct VFS_NODE64 *root = vfs_root64();

		for (int i = 0; i < 64; i++) {
			CHECK64(vfs_walk64(root, root, "/mnt/hello.txt", &held[i]) == 0);
		}
		CHECK64(vfs_walk64(root, root, "/mnt/hello.txt", &cwd) == -23);
		for (int i = 0; i < 64; i++) { vfs_node_put64(held[i]); }
		CHECK64(vfs_walk64(root, root, "/mnt/hello.txt", &cwd) == 0);
		vfs_node_put64(cwd);
		vfs_node_put64(root);
	}
	return 0;
}

/* A volume not cleanly unmounted mounts read-only and is never written. */
static int readonly64(void)
{
	struct UNIX_FILE64 file;
	uint32_t flags;

	CHECK64(stat_size64("/mnt", &flags) == 4096);
	CHECK64(flags == (FILE_DIRECTORY64 | FILE_READONLY64 | FILE_VOLUME_READONLY64));
	CHECK64(stat_size64("/mnt/hello.txt", &flags) == 6);
	CHECK64(flags == (FILE_READONLY64 | FILE_VOLUME_READONLY64));
	CHECK64(open64(&file, "/mnt/hello.txt", FILE_WRITING64) == -30);
	CHECK64(open64(&file, "/mnt/hello.txt", FILE_WRITING64 | FILE_TRUNCATE64) == -30);
	CHECK64(open64(&file, "/mnt/new", FILE_WRITING64 | FILE_CREATE64) == -30);
	CHECK64(open64(&file, "/mnt/hello.txt", FILE_WRITING64 | FILE_CREATE64 |
		FD64_OPEN_EXCL) == -17);
	CHECK64(open64(&file, "/mnt/hello.txt", 0) == 0);
	CHECK64(file.ops->write(&file, "x", 1) == -30 && file.ops->truncate(&file, 0) == -30);
	CHECK64(file.ops->sync(&file) == 0);
	vfs_node_put64(file.node);
	CHECK64(vfs_ext2_shutdown64() == 0 && writes64 == 0 && flushes64 == 0);
	return 0;
}

static int read_all64(const char *path, uint8_t *buffer, size_t size, int64_t *length)
{
	struct UNIX_FILE64 file;

	CHECK64(open64(&file, path, 0) == 0);
	*length = file.ops->read(&file, buffer, size);
	vfs_node_put64(file.node);
	return 0;
}

/* Overwrite, extend, create, grow a directory, truncate through partial
 * indirect blocks, fill the volume and free it again, then shut down clean.
 * test_ext2_64.py checks the result with e2fsck and debugfs.
 */
static int write64(void)
{
	static uint8_t buffer[1 << 16], back[1 << 16];
	struct UNIX_FILE64 file, other;
	char name[201];
	int64_t length, result;
	uint32_t flags;

	CHECK64(writes64 == 1 && flushes64 == 1 && media64[1024 + 58] == 0);
	/* Overwrite in place, then extend across a block with a hole before. */
	CHECK64(open64(&file, "/mnt/hello.txt", FILE_WRITING64) == 0);
	CHECK64(file.ops->write(&file, "HELLO", 5) == 5 && file.offset == 5);
	CHECK64(file.ops->write_at(&file, "0123456789", 10, 4090) == 10 && file.offset == 5);
	CHECK64(file.ops->seek(&file, 0, 2) == 4100 && file.ops->sync(&file) == 0);
	vfs_node_put64(file.node);
	CHECK64(read_all64("/mnt/hello.txt", back, sizeof(back), &length) == 0 && length == 4100);
	CHECK64(memcmp(back, "HELLO\n", 6) == 0 && memcmp(back + 4090, "0123456789", 10) == 0);
	for (int i = 6; i < 4090; i++) { CHECK64(back[i] == 0); }
	/* Create through single indirect blocks. */
	for (int i = 0; i < (int) sizeof(buffer); i++) {
		buffer[i] = (uint8_t) (i * 13 + 1);
	}
	CHECK64(open64(&file, "/mnt/dir/new.txt", FILE_WRITING64 | FILE_CREATE64 |
		FD64_OPEN_EXCL) == 0);
	CHECK64(open64(&other, "/mnt/dir/new.txt", FILE_WRITING64 | FILE_CREATE64 |
		FD64_OPEN_EXCL) == -17);
	CHECK64(file.ops->write(&file, buffer, sizeof(buffer)) == (int64_t) sizeof(buffer));
	CHECK64(file.ops->write(&file, buffer, 70000 - sizeof(buffer)) ==
		70000 - (int64_t) sizeof(buffer));
	vfs_node_put64(file.node);
	CHECK64(stat_size64("/mnt/dir/new.txt", &flags) == 70000 && flags == 0);
	CHECK64(read_all64("/mnt/dir/new.txt", back, sizeof(back), &length) == 0);
	CHECK64(length == (int64_t) sizeof(back) && memcmp(back, buffer, sizeof(back)) == 0);
	/* 30 entries of 208 bytes overflow the root block (19 fit) into a second. */
	memset(name, 'n', 200);
	name[200] = '\0';
	for (int i = 0; i < 30; i++) {
		char path[256];

		name[0] = (char) ('A' + i);
		snprintf(path, sizeof(path), "/mnt/%s", name);
		CHECK64(open64(&file, path, FILE_WRITING64 | FILE_CREATE64 | FD64_OPEN_EXCL) == 0);
		CHECK64(file.ops->write(&file, name, 1) == 1);
		vfs_node_put64(file.node);
	}
	CHECK64(stat_size64("/mnt", &flags) == 8192 && stat_size64("/mnt/hello.txt", &flags) == 4100);
	name[0] = 'A' + 29;
	{
		char path[256];

		snprintf(path, sizeof(path), "/mnt/%s", name);
		CHECK64(stat_size64(path, &flags) == 1);
	}
	/* Double indirect, then shrink into the first block and grow again:
	 * the cut tail reads zeros.
	 */
	memset(buffer, 0x11, 8192);
	CHECK64(open64(&file, "/mnt/deep.bin", FILE_WRITING64 | FILE_CREATE64) == 0);
	CHECK64(file.ops->write(&file, buffer, 8192) == 8192);
	/* The data buffer still holds 0x11: a new block must not keep it. */
	CHECK64(file.ops->write_at(&file, "Z", 1, 5 << 20) == 1);
	CHECK64(file.ops->seek(&file, 0, 2) == (5 << 20) + 1);
	CHECK64(file.ops->truncate(&file, (5 << 20) + 8) == 0);
	CHECK64(file.ops->read_at(&file, back, 8, 5 << 20) == 8);
	CHECK64(memcmp(back, "Z\0\0\0\0\0\0\0", 8) == 0);
	CHECK64(file.ops->truncate(&file, 4097) == 0 && file.ops->truncate(&file, 10000) == 0);
	CHECK64(file.ops->read_at(&file, back, 10000, 0) == 10000);
	for (int i = 0; i < 10000; i++) { CHECK64(back[i] == (i < 4097 ? 0x11 : 0)); }
	vfs_node_put64(file.node);
	/* Partial single and double indirect trims. */
	CHECK64(open64(&file, "/mnt/big.bin", FILE_WRITING64) == 0);
	CHECK64(file.ops->truncate(&file, 50000) == 0);
	CHECK64(file.ops->read_at(&file, back, sizeof(back), 0) == 50000);
	for (int i = 0; i < 50000; i++) { CHECK64(back[i] == (uint8_t) (i * 7)); }
	vfs_node_put64(file.node);
	CHECK64(open64(&file, "/mnt/sparse.bin", FILE_WRITING64) == 0);
	/* Kept data under the double block's boundary child survives the cut. */
	CHECK64(file.ops->write_at(&file, "keep", 4, (9 << 19) - 2) == 4);
	CHECK64(file.ops->truncate(&file, 5 << 20) == 0 && file.ops->truncate(&file, 7 << 20) == 0);
	CHECK64(file.ops->read_at(&file, back, 4, (9 << 19) - 2) == 4 && memcmp(back, "keep", 4) == 0);
	CHECK64(file.ops->read_at(&file, back, 8, (6 << 20) - 2) == 8);
	for (int i = 0; i < 8; i++) { CHECK64(back[i] == 0); }
	vfs_node_put64(file.node);
	/* O_TRUNC empties. */
	CHECK64(open64(&file, "/mnt/dir/note.txt", FILE_WRITING64 | FILE_TRUNCATE64) == 0);
	vfs_node_put64(file.node);
	CHECK64(stat_size64("/mnt/dir/note.txt", &flags) == 0);
	/* Fill the volume: a short write, then ENOSPC; truncation frees it all. */
	CHECK64(open64(&file, "/mnt/fill.bin", FILE_WRITING64 | FILE_CREATE64) == 0);
	do {
		result = file.ops->write(&file, buffer, sizeof(buffer));
	} while (result == (int64_t) sizeof(buffer));
	CHECK64(result >= 0 && file.ops->write(&file, buffer, 1) == -28);
	CHECK64(open64(&other, "/mnt/dir/x", FILE_WRITING64 | FILE_CREATE64) == 0);
	CHECK64(other.ops->write(&other, "x", 1) == -28);
	vfs_node_put64(other.node);
	/* A directory that needs a block it cannot get: the new inode unwinds. */
	for (int i = 0;; i++) {
		char path[256];

		name[0] = (char) ('A' + i);
		snprintf(path, sizeof(path), "/mnt/dir/%s", name);
		result = open64(&other, path, FILE_WRITING64 | FILE_CREATE64);
		if (result != 0) {
			CHECK64(result == -28 && i > 10 && i < 30);
			break;
		}
		vfs_node_put64(other.node);
	}
	CHECK64(file.ops->truncate(&file, 0) == 0);
	CHECK64(file.ops->write(&file, buffer, sizeof(buffer)) == (int64_t) sizeof(buffer));
	CHECK64(file.ops->truncate(&file, 0) == 0);
	/* Past the 1 GiB limit. */
	CHECK64(file.ops->write_at(&file, "x", 1, 1 << 30) == -27);
	CHECK64(file.ops->truncate(&file, (1LL << 30) + 1) == -27);
	CHECK64(file.ops->truncate(&file, -1) == -22);
	/* Shutdown marks the volume clean and seals it. */
	flushes64 = 0;
	CHECK64(vfs_ext2_shutdown64() == 0 && flushes64 == 1 && media64[1024 + 58] == 1);
	CHECK64(file.ops->write(&file, "x", 1) == -30 && file.ops->sync(&file) == 0);
	CHECK64(open64(&other, "/mnt/y", FILE_WRITING64 | FILE_CREATE64) == -30);
	CHECK64(stat_size64("/mnt/hello.txt", &flags) == 4100 && (flags & FILE_VOLUME_READONLY64));
	vfs_node_put64(file.node);
	CHECK64(vfs_ext2_shutdown64() == 0 && flushes64 == 1);
	return 0;
}

static int op64(unsigned int op, const char *path, const char *target)
{
	return vfs_change_path64(NULL, op, path, target);
}

static uint32_t free_count64(int inodes)
{
	const uint8_t *count = media64 + 1024 + (inodes ? 16 : 12);

	return (uint32_t) count[0] | (uint32_t) count[1] << 8 | (uint32_t) count[2] << 16 |
		(uint32_t) count[3] << 24;
}

/* mkdir, link, unlink and rmdir, rename of files and directories, files
 * unlinked or replaced while open, then shutdown. test_ext2_64.py checks
 * the tree with e2fsck and debugfs.
 */
static int names64(void)
{
	static uint8_t buffer[1 << 16];
	struct UNIX_FILE64 file, other;
	struct VFS_NODE64 *cwd = NULL;
	struct FILE_INFO64 info, parent;
	char cwd_path[VFS_PATH_MAX64] = "";
	uint32_t flags, inodes, blocks;
	int64_t length, result;

	CHECK64(op64(VFS_MKDIR64, "/mnt/a", NULL) == 0 && op64(VFS_MKDIR64, "/mnt/a/b", NULL) == 0);
	CHECK64(stat_size64("/mnt/a/b", &flags) == 4096 && flags == FILE_DIRECTORY64);
	CHECK64(vfs_stat_path64(NULL, "/mnt/a/b/../..", &info, NULL) == 0);
	CHECK64(info.identity64 == (1ULL << 62 | 2));
	CHECK64(op64(VFS_MKDIR64, "/mnt/a", NULL) == -17);
	CHECK64(op64(VFS_MKDIR64, "/mnt/hello.txt", NULL) == -17);
	CHECK64(op64(VFS_MKDIR64, "/mnt/missing/x", NULL) == -2);
	CHECK64(op64(VFS_MKDIR64, "/mnt/.", NULL) == -17 && op64(VFS_MKDIR64, "/x", NULL) == -95);
	/* A second name for a file, never a directory, on the same mount. */
	CHECK64(op64(VFS_LINK64, "/mnt/hello.txt", "/mnt/a/h") == 0);
	CHECK64(op64(VFS_LINK64, "/mnt/hello.txt", "/mnt/a/h") == -17);
	CHECK64(op64(VFS_LINK64, "/mnt/hello.txt", "/mnt/a/") == -17);
	CHECK64(op64(VFS_LINK64, "/mnt/a", "/mnt/a2") == -1);
	CHECK64(op64(VFS_LINK64, "/mnt/hello.txt", "/x") == -18);
	CHECK64(op64(VFS_LINK64, "/mnt/big.bin", "/mnt/big2") == 0);
	/* The data stays under the other name. */
	CHECK64(op64(VFS_UNLINK64, "/mnt/hello.txt", NULL) == 0);
	CHECK64(stat_size64("/mnt/hello.txt", &flags) == -2);
	CHECK64(read_all64("/mnt/a/h", buffer, sizeof(buffer), &length) == 0 && length == 6);
	CHECK64(memcmp(buffer, "hello\n", 6) == 0);
	CHECK64(op64(VFS_UNLINK64, "/mnt/hello.txt", NULL) == -2);
	CHECK64(op64(VFS_UNLINK64, "/mnt/a", NULL) == -21 && op64(VFS_UNLINK64, "/mnt/", NULL) == -21);
	CHECK64(op64(VFS_RMDIR64, "/mnt/a/h", NULL) == -20 && op64(VFS_RMDIR64, "/mnt/a", NULL) == -39);
	CHECK64(op64(VFS_RMDIR64, "/mnt/a/b/.", NULL) == -22);
	/* A symlink waits for VFS support; the fake "/" has no name operations. */
	CHECK64(op64(VFS_UNLINK64, "/mnt/link", NULL) == -95 && op64(VFS_UNLINK64, "/mnt", NULL) == -95);
	/* A working directory is busy. */
	CHECK64(vfs_chdir64(&cwd, cwd_path, "/mnt/a/b") == 0);
	CHECK64(op64(VFS_RMDIR64, "/mnt/a/b", NULL) == -16);
	vfs_node_put64(cwd);
	CHECK64(op64(VFS_RMDIR64, "/mnt/a/b", NULL) == 0 && stat_size64("/mnt/a/b", &flags) == -2);
	/* Files across directories and over a file; a second name of the same
	 * file is left alone.
	 */
	CHECK64(op64(VFS_RENAME64, "/mnt/a/h", "/mnt/dir/h2") == 0);
	CHECK64(stat_size64("/mnt/a/h", &flags) == -2 && stat_size64("/mnt/dir/h2", &flags) == 6);
	CHECK64(op64(VFS_RENAME64, "/mnt/dir/h2", "/mnt/dir/note.txt") == 0);
	CHECK64(op64(VFS_RENAME64, "/mnt/dir/note.txt", "/mnt/dir/note.txt") == 0);
	CHECK64(op64(VFS_RENAME64, "/mnt/big.bin", "/mnt/big2") == 0);
	CHECK64(stat_size64("/mnt/big.bin", &flags) == 70000);
	CHECK64(read_all64("/mnt/dir/note.txt", buffer, sizeof(buffer), &length) == 0);
	CHECK64(length == 6 && memcmp(buffer, "hello\n", 6) == 0);
	CHECK64(op64(VFS_RENAME64, "/mnt/missing", "/mnt/z") == -2);
	CHECK64(op64(VFS_RENAME64, "/mnt/a", "/x") == -18 && op64(VFS_RENAME64, "/mnt/a", "/mnt/") == -22);
	/* Directories: across parents (".." follows), into themselves, over
	 * files and over empty and full directories.
	 */
	CHECK64(op64(VFS_MKDIR64, "/mnt/a/d", NULL) == 0 && op64(VFS_MKDIR64, "/mnt/e", NULL) == 0);
	CHECK64(op64(VFS_RENAME64, "/mnt/a/d", "/mnt/e/d") == 0);
	CHECK64(vfs_stat_path64(NULL, "/mnt/e/d/..", &info, NULL) == 0);
	CHECK64(vfs_stat_path64(NULL, "/mnt/e", &parent, NULL) == 0 && info.identity64 == parent.identity64);
	CHECK64(op64(VFS_RENAME64, "/mnt/e", "/mnt/e/d/x") == -22);
	CHECK64(op64(VFS_RENAME64, "/mnt/e", "/mnt/e/x") == -22);
	CHECK64(op64(VFS_RENAME64, "/mnt/dir/note.txt", "/mnt/e") == -21);
	CHECK64(op64(VFS_RENAME64, "/mnt/e", "/mnt/dir/note.txt") == -20);
	CHECK64(op64(VFS_RENAME64, "/mnt/a", "/mnt/e") == -39);
	CHECK64(op64(VFS_MKDIR64, "/mnt/f", NULL) == 0 && op64(VFS_RENAME64, "/mnt/e", "/mnt/f") == 0);
	CHECK64(stat_size64("/mnt/e", &flags) == -2 && stat_size64("/mnt/f/d", &flags) == 4096);
	CHECK64(op64(VFS_RENAME64, "/mnt/f/d", "/mnt/a") == 0);
	CHECK64(vfs_stat_path64(NULL, "/mnt/a/..", &info, NULL) == 0 && info.identity64 == (1ULL << 62 | 2));
	/* The new name splits the record before the old one: x1's slack, left
	 * by x2, takes y, and x3 must merge into y, not x1.
	 */
	CHECK64(op64(VFS_MKDIR64, "/mnt/t", NULL) == 0);
	for (int i = 1; i <= 3; i++) {
		char path[16];

		snprintf(path, sizeof(path), "/mnt/t/x%d", i);
		CHECK64(open64(&file, path, FILE_WRITING64 | FILE_CREATE64) == 0);
		vfs_node_put64(file.node);
	}
	CHECK64(op64(VFS_UNLINK64, "/mnt/t/x2", NULL) == 0);
	CHECK64(op64(VFS_RENAME64, "/mnt/t/x3", "/mnt/t/y") == 0);
	CHECK64(stat_size64("/mnt/t/y", &flags) == 0 && stat_size64("/mnt/t/x3", &flags) == -2);
	CHECK64(op64(VFS_UNLINK64, "/mnt/t/x1", NULL) == 0 && op64(VFS_UNLINK64, "/mnt/t/y", NULL) == 0);
	CHECK64(op64(VFS_RMDIR64, "/mnt/t", NULL) == 0);
	/* An open file outlives its name; the next operation after the last
	 * close frees it.
	 */
	inodes = free_count64(1);
	blocks = free_count64(0);
	memset(buffer, 0x33, 3 * 4096);
	CHECK64(open64(&file, "/mnt/tmp.bin", FILE_WRITING64 | FILE_CREATE64) == 0);
	CHECK64(file.ops->write(&file, buffer, 3 * 4096) == 3 * 4096);
	CHECK64(op64(VFS_UNLINK64, "/mnt/tmp.bin", NULL) == 0 && stat_size64("/mnt/tmp.bin", &flags) == -2);
	CHECK64(file.ops->write(&file, "!", 1) == 1 && file.ops->read_at(&file, buffer, 2, 3 * 4096 - 1) == 2);
	CHECK64(memcmp(buffer, "3!", 2) == 0 && free_count64(1) == inodes - 1);
	vfs_node_put64(file.node);
	CHECK64(free_count64(1) == inodes - 1 && stat_size64("/mnt", &flags) > 0);
	CHECK64(free_count64(1) == inodes && free_count64(0) == blocks);
	/* Replaced while open, and still open at shutdown. */
	CHECK64(open64(&file, "/mnt/o1", FILE_WRITING64 | FILE_CREATE64) == 0);
	CHECK64(file.ops->write(&file, "new", 3) == 3);
	vfs_node_put64(file.node);
	CHECK64(open64(&other, "/mnt/o2", FILE_WRITING64 | FILE_CREATE64) == 0);
	CHECK64(other.ops->write(&other, "old", 3) == 3);
	CHECK64(op64(VFS_RENAME64, "/mnt/o1", "/mnt/o2") == 0);
	CHECK64(other.ops->read_at(&other, buffer, 3, 0) == 3 && memcmp(buffer, "old", 3) == 0);
	vfs_node_put64(other.node);
	CHECK64(open64(&other, "/mnt/s.bin", FILE_WRITING64 | FILE_CREATE64) == 0);
	CHECK64(other.ops->write(&other, "s", 1) == 1 && op64(VFS_UNLINK64, "/mnt/s.bin", NULL) == 0);
	/* A full volume: mkdir unwinds its inode and parent count. */
	inodes = free_count64(1);
	CHECK64(open64(&file, "/mnt/fill.bin", FILE_WRITING64 | FILE_CREATE64) == 0);
	do {
		result = file.ops->write(&file, buffer, sizeof(buffer));
	} while (result == (int64_t) sizeof(buffer));
	CHECK64(op64(VFS_MKDIR64, "/mnt/full", NULL) == -28 && free_count64(1) == inodes - 1);
	/* Links until /mnt/dir needs a block: the last one unwinds its count. */
	{
		char path[256];
		int count;

		memset(path, 'L', sizeof(path) - 1);
		path[sizeof(path) - 1] = '\0';
		memcpy(path, "/mnt/dir/", 9);
		for (count = 0; count < 40; count++) {
			path[9] = (char) ('A' + count);
			result = op64(VFS_LINK64, "/mnt/big.bin", path);
			if (result != 0) { break; }
		}
		CHECK64(result == -28 && count > 10 && count < 40);
		while (count-- > 0) {
			path[9] = (char) ('A' + count);
			CHECK64(op64(VFS_UNLINK64, path, NULL) == 0);
		}
	}
	vfs_node_put64(file.node);
	CHECK64(op64(VFS_UNLINK64, "/mnt/fill.bin", NULL) == 0 && free_count64(1) == inodes);
	CHECK64(vfs_ext2_shutdown64() == 0 && media64[1024 + 58] == 1);
	CHECK64(op64(VFS_MKDIR64, "/mnt/g", NULL) == -30 && op64(VFS_UNLINK64, "/mnt/f", NULL) == -30);
	vfs_node_put64(other.node);
	return 0;
}

static int make64(const char *path, unsigned int mode)
{
	struct UNIX_FILE64 file;
	int status = open64(&file, path, FILE_WRITING64 | FILE_CREATE64 | FD64_OPEN_EXCL |
		FD64_OPEN_MODE64(mode));

	if (status == 0) { vfs_node_put64(file.node); }
	return status;
}

/* Open for `access` (PROCESS_FILE_* bits, or 0 to run it) and close. */
static int try64(const char *path, unsigned int access)
{
	struct UNIX_FILE64 file = {.references = 1, .flags = access != 0 ? access : 1};
	int status = vfs_open_path64(NULL, &file, path, access == 0 ? FD64_OPEN_EXEC64 :
		access & PROCESS_FILE_WRITE64 ? FILE_WRITING64 : 0);

	if (status == 0) { vfs_node_put64(file.node); }
	return status;
}

static int is64(const char *path, uint32_t mode, uint32_t uid, uint32_t gid)
{
	struct FILE_INFO64 info;
	struct VFS_ATTR64 attr;

	return vfs_stat_path64(NULL, path, &info, &attr) == 0 && (attr.mode & 07777) == mode &&
		attr.uid == uid && attr.gid == gid;
}

static int chmod64(const char *path, uint32_t mode)
{
	return vfs_change_attr_path64(NULL, path, mode, VFS_KEEP64, VFS_KEEP64);
}

static int exec_cache64(void)
{
	struct UNIX_FILE64 file, writer;
	char bytes[6];
	int before;

	CHECK64(chmod64("/mnt/hello.txt", 0755) == 0);
	CHECK64(open64(&file, "/mnt/hello.txt", FD64_OPEN_EXEC64) == 0);
	fail_read64 = reads64;
	CHECK64(file.ops->read(&file, bytes, 6) == -5 && file.offset == 0);
	CHECK64(file.ops->read(&file, bytes, 6) == 6 && !memcmp(bytes, "hello\n", 6));
	vfs_node_put64(file.node);
	before = reads64;
	CHECK64(open64(&file, "/mnt/hello.txt", FD64_OPEN_EXEC64) == 0);
	CHECK64(file.ops->read_at(&file, bytes, 6, 0) == 6 && !memcmp(bytes, "hello\n", 6));
	CHECK64(cache_enabled64 ? reads64 == before : reads64 > before);
	CHECK64(open64(&writer, "/mnt/hello.txt", FILE_WRITING64) == 0);
	CHECK64(writer.ops->write_at(&writer, "H", 1, 0) == 1);
	CHECK64(file.ops->read_at(&file, bytes, 6, 0) == 6 && !memcmp(bytes, "Hello\n", 6));
	vfs_node_put64(writer.node);
	vfs_node_put64(file.node);
	return vfs_ext2_shutdown64();
}

static int chown64(const char *path, uint32_t uid, uint32_t gid)
{
	return vfs_change_attr_path64(NULL, path, VFS_KEEP64, uid, gid);
}

#define READ64 PROCESS_FILE_READ64
#define WRITE64 PROCESS_FILE_WRITE64
#define A64 70001U
#define B64 502U
#define GROUP64 80000U

/* Root, user A and user B (who share a group) on each other's files.
 * test_ext2_64.py reads the owners back with debugfs.
 */
static int owners64(void)
{
	const uint32_t keep = VFS_KEEP64;
	struct UNIX_FILE64 file;
	struct FILE_INFO64 info;
	struct VFS_ATTR64 attr;
	struct VFS_NODE64 *cwd = NULL;
	char cwd_path[VFS_PATH_MAX64] = "";

	/* Root: any file, but only programs somebody may run. */
	CHECK64(is64("/mnt", 0755, 0, 0) && make64("/mnt/root", 0) == 0);
	CHECK64(try64("/mnt/root", READ64 | WRITE64) == 0 && try64("/mnt/root", 0) == -13);
	CHECK64(chmod64("/mnt/root", 0100) == 0 && try64("/mnt/root", 0) == 0);
	CHECK64(op64(VFS_MKDIR64 | VFS_MKDIR_MODE64(0), "/mnt/closed", NULL) == 0);
	CHECK64(make64("/mnt/closed/in", 0777) == 0 && op64(VFS_UNLINK64, "/mnt/closed/in", NULL) == 0);
	CHECK64(op64(VFS_MKDIR64 | VFS_MKDIR_MODE64(0777), "/mnt/open", NULL) == 0);
	CHECK64(op64(VFS_MKDIR64 | VFS_MKDIR_MODE64(01777), "/mnt/sticky", NULL) == 0);
	CHECK64(op64(VFS_MKDIR64 | VFS_MKDIR_MODE64(0777), "/mnt/shared", NULL) == 0);
	CHECK64(chown64("/mnt/shared", keep, GROUP64) == 0 && chmod64("/mnt/shared", 02775) == 0);
	CHECK64(make64("/mnt/sticky/root", 0666) == 0 && chown64("/mnt/shared", A64, keep) == 0);
	CHECK64(is64("/mnt/shared", 02775, A64, GROUP64));

	/* A may not change what is root's. */
	become64(A64, A64, GROUP64);
	CHECK64(make64("/mnt/a", 0644) == -13 && make64("/mnt/root", 0644) == -17);
	CHECK64(op64(VFS_MKDIR64, "/mnt/a", NULL) == -13 && op64(VFS_UNLINK64, "/mnt/root", NULL) == -13);
	CHECK64(op64(VFS_MKDIR64, "/mnt/open", NULL) == -17 && op64(VFS_RMDIR64, "/mnt/closed", NULL) == -13);
	CHECK64(op64(VFS_LINK64, "/mnt/root", "/mnt/a") == -13);
	CHECK64(op64(VFS_RENAME64, "/mnt/root", "/mnt/open/a") == -13);
	CHECK64(op64(VFS_UNLINK64, "/mnt/missing", NULL) == -2);
	CHECK64(try64("/mnt/root", READ64) == -13 && try64("/mnt/root", 0) == -13);
	CHECK64(try64("/mnt/hello.txt", READ64) == 0 && try64("/mnt/hello.txt", WRITE64) == -13);
	/* A refused open truncates nothing. */
	file = (struct UNIX_FILE64) {.references = 1, .flags = WRITE64};
	CHECK64(vfs_open_path64(NULL, &file, "/mnt/hello.txt", FILE_WRITING64 |
		FILE_TRUNCATE64) == -13 && file.node == NULL);
	CHECK64(vfs_stat_path64(NULL, "/mnt/hello.txt", &info, NULL) == 0 && info.size64 == 6);
	CHECK64(chmod64("/mnt/root", 0777) == -1 && chown64("/mnt/root", A64, keep) == -1);
	/* Without search permission nothing below is seen, and no cwd is there. */
	CHECK64(try64("/mnt/closed/in", READ64) == -13 && try64("/mnt/closed/..", READ64) == -13);
	CHECK64(vfs_stat_path64(NULL, "/mnt/closed", &info, NULL) == 0);
	CHECK64(open64(&file, "/mnt/closed", FD64_OPEN_DIRECTORY64) == -13);
	CHECK64(open64(&file, "/mnt/open", FD64_OPEN_DIRECTORY64) == 0);
	vfs_node_put64(file.node);
	CHECK64(vfs_chdir64(&cwd, cwd_path, "/mnt/closed") == -13 && cwd == NULL);
	CHECK64(vfs_chdir64(&cwd, cwd_path, "/mnt/open") == 0);
	vfs_node_put64(cwd);
	/* A's own files. */
	now64 = 2000;
	CHECK64(make64("/mnt/open/a", 0640) == 0 && is64("/mnt/open/a", 0640, A64, A64));
	CHECK64(vfs_stat_path64(NULL, "/mnt/open/a", &info, &attr) == 0 && attr.links == 1);
	CHECK64(attr.accessed == 2000 && attr.modified == 2000 && attr.changed == 2000);
	CHECK64(vfs_stat_path64(NULL, "/mnt/open", &info, &attr) == 0 && attr.modified == 2000);
	now64 = 3000;
	CHECK64(chmod64("/mnt/open/a", 0040) == 0 && try64("/mnt/open/a", READ64) == -13);
	CHECK64(vfs_stat_path64(NULL, "/mnt/open/a", &info, &attr) == 0);
	CHECK64(attr.modified == 2000 && attr.changed == 3000);
	CHECK64(chown64("/mnt/open/a", B64, keep) == -1 && chown64("/mnt/open/a", keep, 9) == -1);
	CHECK64(chown64("/mnt/open/a", A64, GROUP64) == 0 && is64("/mnt/open/a", 0040, A64, GROUP64));
	/* Set-ID bits: not for a group A is not in, gone with a write or chown. */
	CHECK64(make64("/mnt/open/s", 0755) == 0 && chmod64("/mnt/open/s", 06755) == 0);
	CHECK64(is64("/mnt/open/s", 06755, A64, A64));
	CHECK64(open64(&file, "/mnt/open/s", FILE_WRITING64) == 0);
	CHECK64(file.ops->write(&file, "x", 1) == 1 && is64("/mnt/open/s", 0755, A64, A64));
	vfs_node_put64(file.node);
	CHECK64(chmod64("/mnt/open/s", 04755) == 0 && chown64("/mnt/open/s", keep, GROUP64) == 0);
	CHECK64(is64("/mnt/open/s", 0755, A64, GROUP64));
	become64(A64, A64, 0);
	CHECK64(chmod64("/mnt/open/s", 02755) == 0 && is64("/mnt/open/s", 0755, A64, GROUP64));
	become64(A64, A64, GROUP64);
	/* A set-group-ID directory hands its group down. */
	CHECK64(make64("/mnt/shared/f", 0660) == 0 && is64("/mnt/shared/f", 0660, A64, GROUP64));
	CHECK64(op64(VFS_MKDIR64 | VFS_MKDIR_MODE64(0700), "/mnt/shared/d", NULL) == 0);
	CHECK64(is64("/mnt/shared/d", 02700, A64, GROUP64));
	CHECK64(make64("/mnt/sticky/a", 0666) == 0 && make64("/mnt/sticky/a2", 0600) == 0);

	/* B: by the group first, then as anybody. */
	become64(B64, B64, GROUP64);
	CHECK64(try64("/mnt/open/a", READ64) == 0 && try64("/mnt/open/a", WRITE64) == -13);
	CHECK64(try64("/mnt/shared/f", READ64 | WRITE64) == 0 && try64("/mnt/shared/d/x", READ64) == -13);
	CHECK64(chmod64("/mnt/shared/f", 0666) == -1 && chown64("/mnt/shared/f", keep, B64) == -1);
	/* In a sticky directory: write to A's file, but leave its name. */
	CHECK64(try64("/mnt/sticky/a", WRITE64) == 0 && op64(VFS_UNLINK64, "/mnt/sticky/a", NULL) == -1);
	CHECK64(op64(VFS_RENAME64, "/mnt/sticky/a", "/mnt/sticky/b") == -1);
	CHECK64(make64("/mnt/sticky/b", 0600) == 0);
	CHECK64(op64(VFS_RENAME64, "/mnt/sticky/b", "/mnt/sticky/a") == -1);
	CHECK64(op64(VFS_RENAME64, "/mnt/sticky/b", "/mnt/sticky/b2") == 0);
	/* Elsewhere the directory decides, not the file. */
	CHECK64(op64(VFS_RENAME64, "/mnt/open/s", "/mnt/open/s2") == 0);
	/* A directory B may not write keeps its "..". */
	become64(A64, A64, 0);
	CHECK64(op64(VFS_MKDIR64 | VFS_MKDIR_MODE64(0755), "/mnt/open/d", NULL) == 0);
	become64(B64, B64, 0);
	CHECK64(op64(VFS_RENAME64, "/mnt/open/d", "/mnt/sticky/d") == -13);
	CHECK64(op64(VFS_RENAME64, "/mnt/open/d", "/mnt/open/e") == 0);
	CHECK64(try64("/mnt/open/a", READ64) == -13 && make64("/mnt/shared/b", 0600) == -13);
	/* The owner class decides for the owner even if others may do more. */
	become64(A64, A64, 0);
	CHECK64(chmod64("/mnt/sticky/a", 0077) == 0 && try64("/mnt/sticky/a", READ64) == -13);
	CHECK64(op64(VFS_UNLINK64, "/mnt/sticky/a", NULL) == 0);
	become64(0, 0, 0);
	CHECK64(op64(VFS_UNLINK64, "/mnt/sticky/a2", NULL) == 0);
	now64 = 1000;
	CHECK64(vfs_ext2_shutdown64() == 0 && chmod64("/mnt/root", 0) == -30);
	return 0;
}

/* Fail write number `fail_write64` of a run of name operations: the
 * operation fails with EIO and so does every later one.
 */
static int namefail64(void)
{
	int result = op64(VFS_MKDIR64, "/mnt/a", NULL);

	if (result == 0) { result = op64(VFS_MKDIR64, "/mnt/b", NULL); }
	if (result == 0) { result = op64(VFS_LINK64, "/mnt/hello.txt", "/mnt/a/h"); }
	if (result == 0) { result = op64(VFS_RENAME64, "/mnt/a", "/mnt/dir/a"); }
	if (result == 0) { result = op64(VFS_RENAME64, "/mnt/dir/note.txt", "/mnt/dir/a/h"); }
	if (result == 0) { result = op64(VFS_RENAME64, "/mnt/dir/a", "/mnt/b"); }
	if (result == 0) { result = op64(VFS_UNLINK64, "/mnt/b/h", NULL); }
	if (result == 0) { result = op64(VFS_RMDIR64, "/mnt/b", NULL); }
	if (writes64 <= fail_write64) {
		CHECK64(result == 0);
		puts("unreached");
		return 0;
	}
	CHECK64(result == -5 && op64(VFS_MKDIR64, "/mnt/z", NULL) == -5);
	CHECK64(vfs_ext2_shutdown64() == -5 && media64[1024 + 58] == 2);
	return 0;
}

/* Fail write number `fail_write64` of an allocating write: the call fails or
 * comes up short, the volume turns read-only with errors recorded, and
 * shutdown does not claim it clean.
 */
static int fail64(void)
{
	static uint8_t buffer[14 * 4096];
	struct UNIX_FILE64 file;
	uint32_t flags;
	int64_t result;

	if (fail_write64 == 0) {
		/* The mount could not mark the volume dirty: it stays read-only. */
		CHECK64(open64(&file, "/mnt/hello.txt", FILE_WRITING64) == -30);
		CHECK64(vfs_ext2_shutdown64() == 0 && media64[1024 + 58] == 1);
		return 0;
	}
	memset(buffer, 0x5a, sizeof(buffer));
	CHECK64(open64(&file, "/mnt/dir/new.txt", FILE_WRITING64 | FILE_CREATE64) == 0 ||
		writes64 > fail_write64);
	if (writes64 <= fail_write64) {
		result = file.ops->write(&file, buffer, sizeof(buffer));
		if (writes64 <= fail_write64) {
			/* Past the scenario's last write: tell the runner to stop. */
			CHECK64(result == (int64_t) sizeof(buffer));
			vfs_node_put64(file.node);
			puts("unreached");
			return 0;
		}
		CHECK64(result == -5 || (result >= 0 && result < (int64_t) sizeof(buffer)));
		CHECK64(file.ops->write(&file, "x", 1) == -5 && file.ops->sync(&file) == -5);
		CHECK64(file.ops->truncate(&file, 0) == -5);
		vfs_node_put64(file.node);
	}
	CHECK64(open64(&file, "/mnt/hello.txt", FILE_WRITING64) == -5);
	CHECK64(stat_size64("/mnt/hello.txt", &flags) == 6 && (flags & FILE_VOLUME_READONLY64));
	CHECK64(vfs_ext2_shutdown64() == -5 && media64[1024 + 58] == 2);
	return 0;
}

/* A failed flush fails the volume for good, even once the device recovers.
 * At shutdown it is reported, so the caller can refuse to power off.
 */
static int flushfail64(int shutdown)
{
	struct UNIX_FILE64 file;

	CHECK64(open64(&file, "/mnt/hello.txt", FILE_WRITING64) == 0);
	CHECK64(file.ops->write(&file, "x", 1) == 1);
	fail_flush64 = 1;
	CHECK64((shutdown ? vfs_ext2_shutdown64() : file.ops->sync(&file)) == -5);
	fail_flush64 = 0;
	CHECK64(media64[1024 + 58] == 2 && file.ops->sync(&file) == -5);
	CHECK64(file.ops->write(&file, "x", 1) == -5);
	vfs_node_put64(file.node);
	CHECK64(vfs_ext2_shutdown64() == -5 && media64[1024 + 58] == 2);
	return 0;
}

int main(int argc, char **argv)
{
	FILE *image;
	long bytes;
	int expected = 0;
	struct UNIX_FILE64 file;
	uint8_t buffer[16];
	uint32_t flags;

	if (argc != 3) { return 2; }
	image = fopen(argv[1], "rb");
	CHECK64(image != NULL && fseek(image, 0, SEEK_END) == 0);
	bytes = ftell(image);
	CHECK64(bytes > 0 && bytes % 512 == 0 && fseek(image, 0, SEEK_SET) == 0);
	media64 = malloc((size_t) bytes);
	CHECK64(media64 != NULL && fread(media64, 1, (size_t) bytes, image) == (size_t) bytes);
	fclose(image);
	sectors64 = (uint64_t) bytes / 512;
	if (strchr(argv[2], '=') != NULL) { expected = atoi(strchr(argv[2], '=') + 1); }
	cache_enabled64 = !strcmp(argv[2], "exec");
	/* The mount's own dirty-state write is write 0. */
	if (strncmp(argv[2], "fail=", 5) == 0 || strncmp(argv[2], "namefail=", 9) == 0) {
		fail_write64 = expected;
	}

	if (strncmp(argv[2], "mount=", 6) == 0) {
		CHECK64(vfs_mount64(&fake_mount64, &fake_root64, NULL) == 0);
		CHECK64(vfs_ext2_mount64("/mnt") == expected);
	} else {
		/* A valid volume still needs "/" to hang on. */
		CHECK64(vfs_ext2_mount64("/mnt") == -5);
		CHECK64(vfs_mount64(&fake_mount64, &fake_root64, NULL) == 0);
		CHECK64(vfs_ext2_mount64("/mnt") == 0 && vfs_ext2_mount64("/mnt") == -16);
		if (strcmp(argv[2], "valid") == 0) {
			CHECK64(valid64() == 0);
		} else if (cache_enabled64 || !strcmp(argv[2], "exec-nomem")) {
			CHECK64(exec_cache64() == 0);
		} else if (strcmp(argv[2], "readonly") == 0) {
			CHECK64(readonly64() == 0);
		} else if (strcmp(argv[2], "write") == 0) {
			CHECK64(write64() == 0);
		} else if (strcmp(argv[2], "names") == 0) {
			CHECK64(names64() == 0);
		} else if (strcmp(argv[2], "owners") == 0) {
			CHECK64(owners64() == 0);
		} else if (strncmp(argv[2], "flushfail=", 10) == 0) {
			CHECK64(flushfail64(expected) == 0);
		} else if (strncmp(argv[2], "fail=", 5) == 0) {
			CHECK64(fail64() == 0);
		} else if (strncmp(argv[2], "namefail=", 9) == 0) {
			CHECK64(namefail64() == 0);
		} else if (strncmp(argv[2], "alloc=", 6) == 0) {
			CHECK64(open64(&file, "/mnt/hello.txt", FILE_WRITING64) == 0);
			CHECK64(file.ops->write_at(&file, "x", 1, 8192) == expected);
			vfs_node_put64(file.node);
		} else if (strncmp(argv[2], "create=", 7) == 0) {
			CHECK64(open64(&file, "/mnt/c", FILE_WRITING64 | FILE_CREATE64) == expected);
		} else if (strncmp(argv[2], "truncate=", 9) == 0) {
			CHECK64(open64(&file, "/mnt/big.bin", FILE_WRITING64) == 0);
			CHECK64(file.ops->truncate(&file, 0) == expected);
			vfs_node_put64(file.node);
		} else if (strncmp(argv[2], "lookup=", 7) == 0) {
			CHECK64(stat_size64("/mnt/hello.txt", &flags) == expected);
		} else if (strncmp(argv[2], "open=", 5) == 0) {
			CHECK64(open64(&file, "/mnt/big.bin", 0) == expected);
		} else if (strncmp(argv[2], "read=", 5) == 0) {
			CHECK64(open64(&file, "/mnt/big.bin", 0) == 0);
			CHECK64(file.ops->read_at(&file, buffer, 1, 0) == 1);
			CHECK64(file.ops->read_at(&file, buffer, 1, 12 * 4096) == expected);
			vfs_node_put64(file.node);
		} else {
			return 2;
		}
	}
	CHECK64(irq_depth64 == 0 && !locked64);
	image = fopen(argv[1], "wb");
	CHECK64(image != NULL && fwrite(media64, 1, (size_t) bytes, image) == (size_t) bytes);
	CHECK64(fclose(image) == 0);
	free(media64);
	return 0;
}
