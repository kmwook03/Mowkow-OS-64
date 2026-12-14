/* ext2_64.c over a real mke2fs image: ext2_64_host IMAGE CASE.
 * CASE is "valid" or "<step>=<errno>" with step mount, lookup, read or open;
 * test_ext2_64.py builds the image and its corruptions.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <block64.h>
#include <fd64.h>
#include <mutex64.h>
#include <process_file64.h>
#include <vfs64.h>

#define CHECK64(condition) do { \
	if (!(condition)) { \
		fprintf(stderr, "ext2 check failed at line %d\n", __LINE__); \
		return 1; \
	} \
} while (0)

static int irq_depth64, locked64;
static uint8_t *media64;
static uint64_t sectors64;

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
	memcpy(dst, media64 + lba * 512, (size_t) count * 512);
	return 0;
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
	int status = vfs_stat_path64(NULL, path, &info);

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

	CHECK64(stat_size64("/mnt", &flags) == 4096);
	CHECK64(flags == (FILE_DIRECTORY64 | FILE_READONLY64 | FILE_VOLUME_READONLY64));
	CHECK64(open64(&file, "/mnt/hello.txt", 0) == 0 && file.node != NULL);
	CHECK64(file.ops->read(&file, buffer, 100) == 6 && memcmp(buffer, "hello\n", 6) == 0);
	CHECK64(file.ops->read(&file, buffer, 100) == 0 && file.ops->sync(&file) == 0);
	CHECK64(file.ops->write == NULL && file.ops->truncate == NULL);
	CHECK64(file.ops->seek(&file, -2, 2) == 4 && file.ops->read(&file, buffer, 9) == 2);
	CHECK64(file.ops->seek(&file, 100, 0) == 100 && file.ops->read(&file, buffer, 9) == 0);
	CHECK64(file.ops->seek(&file, -101, 1) == -22);
	vfs_node_put64(file.node);
	/* Nested names, ".." inside ext2 and out over the mount. */
	CHECK64(stat_size64("/mnt/dir/../dir/note.txt", &flags) == 5);
	CHECK64(flags == (FILE_READONLY64 | FILE_VOLUME_READONLY64));
	CHECK64(vfs_chdir64(&cwd, cwd_path, "/mnt/dir") == 0);
	CHECK64(strcmp(cwd_path, "/mnt/dir") == 0 && open64(&file, "/mnt/dir/note.txt", 0) == 0);
	CHECK64(file.ops->read_at(&file, buffer, 9, 1) == 4 && memcmp(buffer, "xt2\n", 4) == 0);
	vfs_node_put64(file.node);
	{
		struct FILE_INFO64 info;

		CHECK64(vfs_stat_path64(cwd, "../..", &info) == 0 && info.identity64 == 1);
		CHECK64(vfs_stat_path64(cwd, "..", &info) == 0 && info.identity64 == (1ULL << 62 | 2));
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
	/* Read-only and type errors. */
	CHECK64(open64(&file, "/mnt/hello.txt", FILE_WRITING64) == -30);
	CHECK64(open64(&file, "/mnt/hello.txt", FILE_WRITING64 | FILE_TRUNCATE64) == -30);
	CHECK64(open64(&file, "/mnt/new", FILE_WRITING64 | FILE_CREATE64) == -30);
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

	if (strncmp(argv[2], "mount=", 6) == 0) {
		CHECK64(vfs_mount64(&fake_mount64, &fake_root64, NULL) == 0);
		CHECK64(vfs_ext2_mount64() == expected);
	} else {
		/* A valid volume still needs "/" to hang on. */
		CHECK64(vfs_ext2_mount64() == -5);
		CHECK64(vfs_mount64(&fake_mount64, &fake_root64, NULL) == 0);
		CHECK64(vfs_ext2_mount64() == 0 && vfs_ext2_mount64() == -16);
		if (strcmp(argv[2], "valid") == 0) {
			CHECK64(valid64() == 0);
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
	free(media64);
	return 0;
}
