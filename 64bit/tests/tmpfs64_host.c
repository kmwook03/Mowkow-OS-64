#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <fd64.h>
#include <memory64.h>
#include <mutex64.h>
#include <process_file64.h>
#include <vfs64.h>

#include "vfs_user64.h"

#define CHECK64(condition) do { \
	if (!(condition)) { \
		fprintf(stderr, "tmpfs check failed at line %d\n", __LINE__); \
		return 1; \
	} \
} while (0)

static int irq_depth64, locked64, fail_alloc64, live_blocks64;
static size_t live_bytes64;
struct MEMMAN64 memman64;

uint64_t platform_irq_save64(void) { return (uint64_t) irq_depth64++; }
void platform_irq_restore64(uint64_t state)
{
	assert((uint64_t) --irq_depth64 == state);
}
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
uintptr_t memman64_alloc_4k(struct MEMMAN64 *man, size_t size)
{
	void *block;

	assert(man == &memman64 && size != 0 && size % 4096 == 0 && locked64);
	if (fail_alloc64) { return 0; }
	block = aligned_alloc(4096, size);
	assert(block != NULL);
	/* Garbage the allocator may hand back; tmpfs must zero it. */
	memset(block, 0xa5, size);
	live_blocks64++;
	live_bytes64 += size;
	return (uintptr_t) block;
}
int memman64_free_4k(struct MEMMAN64 *man, uintptr_t address, size_t size)
{
	assert(man == &memman64 && address != 0 && size % 4096 == 0);
	live_blocks64--;
	live_bytes64 -= size;
	free((void *) address);
	return 0;
}

/* "/" is a fake two-entry tree: tmp (directory) and file. */
static struct VFS_MOUNT64 fake_mount64;
static int fake_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out);
static int fake_stat64(struct VFS_NODE64 *node, struct FILE_INFO64 *info)
{
	*info = (struct FILE_INFO64) {.identity64 = node->identity};
	return 0;
}
static const struct VFS_NODE_OPS64 fake_ops64 = {.lookup = fake_lookup64, .stat = fake_stat64};
static struct VFS_NODE64 fake_root64 = {1, VFS_NODE_DIR64, 1, &fake_mount64, &fake_ops64};
static struct VFS_NODE64 fake_tmp64 = {1, VFS_NODE_DIR64, 2, &fake_mount64, &fake_ops64};
static struct VFS_NODE64 fake_file64 = {1, VFS_NODE_FILE64, 3, &fake_mount64, &fake_ops64};

static int fake_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out)
{
	struct VFS_NODE64 *node = NULL;

	if (dir == &fake_tmp64 && strcmp(name, "..") == 0) { node = &fake_root64; }
	if (dir == &fake_root64 && strcmp(name, "tmp") == 0) { node = &fake_tmp64; }
	if (dir == &fake_root64 && strcmp(name, "file") == 0) { node = &fake_file64; }
	if (node == NULL) { return -2; }
	vfs_node_get64(node);
	*out = node;
	return 0;
}

static int open64(struct UNIX_FILE64 *file, const char *path, unsigned int flags)
{
	memset(file, 0, sizeof(*file));
	file->references = 1;
	file->flags = PROCESS_FILE_READ64 | PROCESS_FILE_WRITE64;
	return vfs_open_path64(NULL, file, path, flags);
}

static int64_t size64(const char *path)
{
	struct FILE_INFO64 info;
	int status = vfs_stat_path64(NULL, path, &info, NULL);

	return status != 0 ? status : (int64_t) info.size64;
}

int main(void)
{
	const unsigned int create = FILE_WRITING64 | FILE_CREATE64;
	struct UNIX_FILE64 a, b, untouched;
	struct VFS_NODE64 *cwd = NULL;
	char cwd_path[VFS_PATH_MAX64] = "";
	struct FILE_INFO64 info;
	char buffer[32];

	CHECK64(vfs_tmpfs_mount64() == -5);
	CHECK64(vfs_mount64(&fake_mount64, &fake_root64, NULL) == 0);
	CHECK64(vfs_tmpfs_mount64() == 0 && vfs_tmpfs_mount64() == -16);
	/* /tmp is the tmpfs root, distinct from FAT-style identities. */
	CHECK64(vfs_stat_path64(NULL, "/tmp", &info, NULL) == 0);
	CHECK64(info.flags64 == FILE_DIRECTORY64 && info.identity64 == 1ULL << 63);

	/* Flag validation and missing names leave the OFD untouched. */
	CHECK64(open64(&untouched, "/tmp/a", 0) == -2);
	CHECK64(untouched.node == NULL && untouched.ops == NULL);
	CHECK64(open64(&a, "/tmp/a", FILE_CREATE64) == -22);
	CHECK64(open64(&a, "/tmp/a", FILE_WRITING64 | FD64_OPEN_EXCL) == -22);
	CHECK64(open64(&a, "/tmp/", create) == -21);
	CHECK64(open64(&a, "/tmp/a", create | FD64_OPEN_EXCL) == 0);
	CHECK64(a.node != NULL && a.ops != NULL && a.node->references == 2);
	CHECK64(open64(&b, "/tmp/a", create | FD64_OPEN_EXCL) == -17);
	CHECK64(open64(&b, "/tmp/a/", 0) == -20);
	CHECK64(open64(&b, "/tmp/a/x", create) == -20);
	CHECK64(open64(&b, "/tmp/A", 0) == -2);

	/* Cursor I/O, then positional I/O over a hole that reads as zeros. */
	CHECK64(a.ops->write(&a, "hello", 5) == 5 && a.offset == 5);
	CHECK64(a.ops->seek(&a, 0, 0) == 0 && a.ops->read(&a, buffer, 32) == 5);
	CHECK64(memcmp(buffer, "hello", 5) == 0 && a.ops->read(&a, buffer, 32) == 0);
	CHECK64(a.ops->write_at(&a, "x", 1, 10) == 1 && a.offset == 5);
	CHECK64(a.ops->read_at(&a, buffer, 32, 3) == 8 && a.offset == 5);
	CHECK64(memcmp(buffer, "lo\0\0\0\0\0x", 8) == 0);
	CHECK64(a.ops->read_at(&a, buffer, 32, 11) == 0 && a.ops->read_at(&a, buffer, 1, 99) == 0);
	CHECK64(a.ops->seek(&a, 0, 2) == 11 && a.ops->seek(&a, -1, 1) == 10);
	CHECK64(a.ops->seek(&a, -11, 1) == -22 && a.offset == 10);
	CHECK64(a.ops->seek(&a, INT64_MAX, 1) == -75 && a.offset == 10);
	CHECK64(a.ops->stat(&a, &info) == 0 && info.size64 == 11 && info.flags64 == 0);
	CHECK64(info.identity64 == a.node->identity && info.identity64 > 1ULL << 63);
	CHECK64(a.ops->sync(&a) == 0 && size64("/tmp/a") == 11);

	/* A second OFD shares data, not the cursor; TRUNC empties and frees. */
	CHECK64(open64(&b, "/tmp/./a", FILE_WRITING64) == 0 && b.node == a.node);
	CHECK64(b.offset == 0 && a.node->references == 3);
	CHECK64(b.ops->read(&b, buffer, 2) == 2 && memcmp(buffer, "he", 2) == 0);
	vfs_node_put64(b.node);

	/* Truncate keeps every cursor; the cut bytes come back as zeros. */
	CHECK64(a.ops->truncate(&a, 2) == 0 && a.offset == 10 && size64("/tmp/a") == 2);
	CHECK64(a.ops->truncate(&a, 6) == 0 && a.ops->read_at(&a, buffer, 32, 0) == 6);
	CHECK64(memcmp(buffer, "he\0\0\0\0", 6) == 0);
	CHECK64(a.ops->truncate(&a, -1) == -22);
	CHECK64(a.ops->truncate(&a, (int64_t) UINT32_MAX + 1) == -27);
	CHECK64(a.ops->write_at(&a, "x", 1, UINT32_MAX) == -27);
	CHECK64(a.ops->write_at(&a, "x", 0, INT64_MAX) == 0 && size64("/tmp/a") == 6);
	/* Growth without memory keeps the old size and contents. */
	fail_alloc64 = 1;
	CHECK64(a.ops->write_at(&a, "y", 1, 4096) == -28);
	CHECK64(a.ops->truncate(&a, 8192) == -28 && size64("/tmp/a") == 6);
	fail_alloc64 = 0;
	CHECK64(a.ops->write_at(&a, "y", 1, 4096) == 1 && size64("/tmp/a") == 4097);
	CHECK64(a.ops->read_at(&a, buffer, 6, 0) == 6 && memcmp(buffer, "he\0\0\0\0", 6) == 0);
	CHECK64(live_blocks64 == 1 && live_bytes64 == 8192);
	CHECK64(open64(&b, "/tmp/a", FILE_WRITING64 | FILE_TRUNCATE64) == 0);
	CHECK64(size64("/tmp/a") == 0 && live_blocks64 == 0);
	vfs_node_put64(b.node);
	vfs_node_put64(a.node);
	CHECK64(a.node->references == 1);

	/* Working directory inside tmpfs; ".." climbs back over the mount. */
	CHECK64(vfs_chdir64(&cwd, cwd_path, "/tmp") == 0 && strcmp(cwd_path, "/tmp") == 0);
	memset(&b, 0, sizeof(b));
	CHECK64(vfs_open_path64(cwd, &b, "rel", create) == 0 && size64("/tmp/rel") == 0);
	vfs_node_put64(b.node);
	CHECK64(vfs_stat_path64(cwd, "..", &info, NULL) == 0 && info.identity64 == 1);
	CHECK64(vfs_stat_path64(cwd, "../file", &info, NULL) == 0 && info.identity64 == 3);
	vfs_node_put64(cwd);

	/* Names are exact bytes; the slot table runs out as ENOSPC. */
	CHECK64(open64(&b, "/tmp/한글 이름", create) == 0);
	vfs_node_put64(b.node);
	for (int i = 3; i < 64; i++) {
		char name[16];

		snprintf(name, sizeof(name), "/tmp/f%d", i);
		CHECK64(open64(&b, name, create) == 0);
		vfs_node_put64(b.node);
	}
	CHECK64(open64(&b, "/tmp/full", create) == -28 && b.node == NULL);
	CHECK64(open64(&b, "/tmp/f63", 0) == 0);
	vfs_node_put64(b.node);
	/* An unlinked file lives on in its OFDs; the name is free at once. */
	CHECK64(vfs_change_path64(NULL, VFS_UNLINK64, "/tmp/none", NULL) == -2);
	CHECK64(vfs_change_path64(NULL, VFS_RMDIR64, "/tmp/f63", NULL) == -20);
	CHECK64(open64(&a, "/tmp/f63", FILE_WRITING64) == 0 && a.ops->write(&a, "old", 3) == 3);
	CHECK64(vfs_change_path64(NULL, VFS_UNLINK64, "/tmp/f63", NULL) == 0);
	CHECK64(size64("/tmp/f63") == -2 && open64(&b, "/tmp/f63", create) == -28);
	CHECK64(a.ops->read_at(&a, buffer, 32, 0) == 3 && live_blocks64 == 1);
	vfs_node_put64(a.node);
	CHECK64(live_blocks64 == 0 && open64(&b, "/tmp/f63", create) == 0);
	CHECK64(size64("/tmp/f63") == 0);
	vfs_node_put64(b.node);
	CHECK64(vfs_change_path64(NULL, VFS_UNLINK64, "/tmp/f63", NULL) == 0);
	/* /tmp is sticky and anybody's; files belong to who made them. */
	struct VFS_ATTR64 attr;

	CHECK64(vfs_stat_path64(NULL, "/tmp", &info, &attr) == 0);
	CHECK64(attr.mode == (UNIX64_S_IFDIR | 01777) && attr.uid == 0);
	CHECK64(vfs_change_path64(NULL, VFS_UNLINK64, "/tmp/f62", NULL) == 0);
	become64(501, 501, 0);
	now64 = 2000;
	CHECK64(open64(&a, "/tmp/mine", create | FD64_OPEN_MODE64(0604)) == 0);
	CHECK64(a.node->ops->attr(a.node, &attr) == 0 && attr.mode == (UNIX64_S_IFREG | 0604));
	CHECK64(attr.uid == 501 && attr.gid == 501 && attr.links == 1 && attr.modified == 2000);
	CHECK64(open64(&b, "/tmp/f61", 0) == -13 && b.node == NULL);
	CHECK64(vfs_change_path64(NULL, VFS_UNLINK64, "/tmp/f61", NULL) == -1);
	become64(502, 502, 0);
	now64 = 3000;
	CHECK64(open64(&b, "/tmp/mine", FILE_WRITING64 | FILE_TRUNCATE64) == -13);
	b = (struct UNIX_FILE64) {.references = 1, .flags = PROCESS_FILE_READ64};
	CHECK64(vfs_open_path64(NULL, &b, "/tmp/mine", 0) == 0);
	vfs_node_put64(b.node);
	b = (struct UNIX_FILE64) {.references = 1, .flags = PROCESS_FILE_READ64};
	CHECK64(vfs_open_path64(NULL, &b, "/tmp/mine", FD64_OPEN_EXEC64) == -13);
	CHECK64(vfs_change_attr64(a.node, 0777, VFS_KEEP64, VFS_KEEP64) == -1);
	CHECK64(vfs_change_path64(NULL, VFS_UNLINK64, "/tmp/mine", NULL) == -1);
	become64(501, 501, 0);
	CHECK64(vfs_change_attr_path64(NULL, "/tmp/mine", 0400, VFS_KEEP64, VFS_KEEP64) == 0);
	/* What is open stays writable. */
	CHECK64(a.ops->write(&a, "x", 1) == 1 && a.node->ops->attr(a.node, &attr) == 0);
	CHECK64(attr.mode == (UNIX64_S_IFREG | 0400) && attr.modified == 3000);
	CHECK64(vfs_change_path64(NULL, VFS_UNLINK64, "/tmp/mine", NULL) == 0);
	CHECK64(a.node->ops->attr(a.node, &attr) == 0 && attr.links == 0);
	vfs_node_put64(a.node);
	CHECK64(vfs_change_attr_path64(NULL, "/tmp", 0777, VFS_KEEP64, VFS_KEEP64) == -1);
	/* The fake root keeps no attributes: root's, and fixed. */
	CHECK64(vfs_stat_path64(NULL, "/file", &info, &attr) == 0 && attr.mode == 0);
	CHECK64(vfs_change_attr_path64(NULL, "/file", 0777, VFS_KEEP64, VFS_KEEP64) == -95);
	become64(0, 0, 0);
	CHECK64(irq_depth64 == 0 && !locked64);
	puts("tmpfs: open/create, cursor and positional I/O, holes, truncate, ENOSPC, cwd: PASS");
	return 0;
}
