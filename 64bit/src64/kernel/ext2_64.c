/* ext2 on the first MBR slice of type 0x83, normally "/".
 *
 * Accepted format (docs/unix/storage.md): revision 1, 4096-byte blocks and
 * fragments, 128-byte inodes, first data block 0, 32768 blocks per group,
 * no compat features, incompat FILETYPE at most, ro_compat SPARSE_SUPER at
 * most. Anything else is ENOTSUP; a bad magic is EINVAL; geometry, pointers
 * or records that do not fit are EIO. Every pointer is range-checked before
 * use and every walk is bounded by the inode's size.
 *
 * Writes go straight to the slice in the storage.md order: bitmap and
 * counts, then data, then indirect blocks, then the inode, then the
 * directory entry. Frees run the other way: pointer first, then bitmap.
 * Nothing dirty stays in memory, so a failed write loses only that write;
 * it marks the volume with errors and makes it read-only until host fsck. A
 * failed flush does the same.
 */
#include <arch/platform64.h>
#include <block64.h>
#include <fd64.h>
#include <kstring64.h>
#include <memory64.h>
#include <mutex64.h>
#include <process_file64.h>
#include <unix_wait64.h>
#include <vfs64.h>

#define EXT2_BLOCK64 4096U
#define EXT2_SECTORS64 (EXT2_BLOCK64 / BLOCK64_SECTOR_SIZE)
#define EXT2_POINTERS64 (EXT2_BLOCK64 / 4U)
#define EXT2_INODE_SIZE64 128U
#define EXT2_INODES_PER_BLOCK64 (EXT2_BLOCK64 / EXT2_INODE_SIZE64)
#define EXT2_GROUP_BLOCKS64 (8U * EXT2_BLOCK64)
#define EXT2_ROOT_INO64 2U
#define EXT2_NODES64 64
/* 12 direct, single and double indirect cover far more; storage.md caps it. */
#define EXT2_FILE_MAX64 (1ULL << 30)
/* Bit 62 keeps identities clear of FAT slots and tmpfs (bit 63). */
#define EXT2_IDENTITY64 (1ULL << 62)
#define EXT2_PARTITION_TYPE64 0x83U
#define EXT2_TYPE_MASK64 0xf000U
#define EXT2_REGULAR64 0x8000U
#define EXT2_DIRECTORY64 0x4000U
#define EXT2_LINK_MAX64 32000U
/* s_state: cleanly unmounted, or errors seen. 0 means mounted read-write. */
#define EXT2_STATE_CLEAN64 1U
#define EXT2_STATE_ERRORS64 2U

struct EXT2_INODE64 {
	uint32_t ino;
	struct VFS_ATTR64 attr;
	/* i_blocks: 512-byte units of data and indirect blocks. */
	uint32_t sectors;
	uint64_t size;
	uint32_t block[15];
};

struct EXT2_NODE64 {
	struct VFS_NODE64 node;
	uint32_t ino;
	int executing;
};

/* A directory record: its inode (0 when absent), block, offset, and the
 * offset of the record before it in that block (its own when first).
 */
struct EXT2_PLACE64 {
	uint32_t ino;
	uint32_t block;
	uint32_t offset;
	uint32_t previous;
};

static int ext2_readdir64(struct VFS_NODE64 *dir, uint64_t pos,
	struct UNIX_DIRENT64 *entry);
static int ext2_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out);
static int ext2_stat64(struct VFS_NODE64 *node, struct FILE_INFO64 *info);
static int ext2_open64(struct VFS_NODE64 *dir, const char *name, unsigned int flags,
	struct UNIX_FILE64 *file);
static int ext2_mkdir64(struct VFS_NODE64 *dir, const char *name, uint32_t mode);
static int ext2_attr64(struct VFS_NODE64 *node, struct VFS_ATTR64 *attr);
static int ext2_change_attr64(struct VFS_NODE64 *node, uint32_t mode, uint32_t uid,
	uint32_t gid);
static int ext2_remove64(struct VFS_NODE64 *dir, const char *name, int directory);
static int ext2_link64(struct VFS_NODE64 *node, struct VFS_NODE64 *dir, const char *name);
static int ext2_rename64(struct VFS_NODE64 *dir, const char *name, struct VFS_NODE64 *to,
	const char *target);
static const struct VFS_NODE_OPS64 ext2_ops64 = {
	.readdir = ext2_readdir64,
	.lookup = ext2_lookup64,
	.stat = ext2_stat64,
	.open = ext2_open64,
	.mkdir = ext2_mkdir64,
	.remove = ext2_remove64,
	.link = ext2_link64,
	.rename = ext2_rename64,
	.attr = ext2_attr64,
	.change_attr = ext2_change_attr64,
};

static int64_t ext2_read64(struct UNIX_FILE64 *file, void *buffer, size_t size);
static int64_t ext2_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size);
static int64_t ext2_seek64(struct UNIX_FILE64 *file, int64_t offset, int whence);
static int ext2_file_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info);
static int ext2_truncate64(struct UNIX_FILE64 *file, int64_t size);
static int ext2_sync64(struct UNIX_FILE64 *file);
static int64_t ext2_read_at64(struct UNIX_FILE64 *file, void *buffer, size_t size,
	int64_t offset);
static int64_t ext2_write_at64(struct UNIX_FILE64 *file, const void *buffer, size_t size,
	int64_t offset);
static const struct PROCESS_FILE_OPS64 ext2_file_ops64 = {
	.read = ext2_read64,
	.write = ext2_write64,
	.seek = ext2_seek64,
	.stat = ext2_file_stat64,
	.truncate = ext2_truncate64,
	.sync = ext2_sync64,
	.read_at = ext2_read_at64,
	.write_at = ext2_write_at64,
};

/* Geometry is fixed once mounted. The mutex, taken after an OFD's and before
 * the block device's, guards the buffers, the superblock copy and the
 * writable/failed state. Buffer owners: meta for group descriptors and
 * inode tables, bitmap for allocation, data for file and directory blocks,
 * tree[0]/tree[1] for the single/double indirect block on a path, old for
 * indirect blocks being freed.
 */
static struct MUTEX64 ext2_mutex64;
static struct BLOCK64_SLICE ext2_slice64;
static uint32_t ext2_blocks64, ext2_inodes64, ext2_inodes_per_group64, ext2_groups64;
static uint32_t ext2_first_ino64;
/* Blocks below this hold the superblock and group descriptors. */
static uint32_t ext2_first_free64;
static int ext2_writable64, ext2_failed64;
static uint8_t ext2_super64[1024];
static uint8_t ext2_meta64[EXT2_BLOCK64];
static uint8_t ext2_bitmap64[EXT2_BLOCK64];
static uint8_t ext2_data64[EXT2_BLOCK64];
static uint8_t ext2_tree64[2][EXT2_BLOCK64];
static uint8_t ext2_old64[2][EXT2_BLOCK64];
static const uint8_t ext2_zero64[EXT2_BLOCK64];

static struct VFS_MOUNT64 ext2_mount64;
static struct EXT2_NODE64 ext2_nodes64[EXT2_NODES64];
/* Files unlinked while a node still named them, freed by reap64() under the
 * mutex once none does. Each orphan kept past a reap holds its own node
 * slot, and one operation adds at most one more.
 */
static uint32_t ext2_orphans64[EXT2_NODES64 + 1];
/* Permanently owned here, so its count never reaches zero. */
static struct EXT2_NODE64 ext2_root64 = {
	.node = {
		.references = 1,
		.type = VFS_NODE_DIR64,
		.identity = EXT2_IDENTITY64 | EXT2_ROOT_INO64,
		.mount = &ext2_mount64,
		.ops = &ext2_ops64,
	},
	.ino = EXT2_ROOT_INO64,
};

static uint32_t le32(const uint8_t *p)
{
	return (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 |
		(uint32_t) p[3] << 24;
}

static uint16_t le16(const uint8_t *p)
{
	return (uint16_t) (p[0] | p[1] << 8);
}

static void put32(uint8_t *p, uint32_t value)
{
	for (int i = 0; i < 4; i++) { p[i] = (uint8_t) (value >> (8 * i)); }
}

static void put16(uint8_t *p, uint16_t value)
{
	p[0] = (uint8_t) value;
	p[1] = (uint8_t) (value >> 8);
}

/* 0 when writes may start, EIO after a failure, else EROFS. */
static int writable_status64(void)
{
	return ext2_failed64 ? -5 : ext2_writable64 ? 0 : -30;
}

static int write_super64(void)
{
	return block64_slice_write(&ext2_slice64, 2, 2, ext2_super64) == 0 ? 0 : -5;
}

/* A write failed: stop writing and, best effort, record the errors state
 * so the next mount stays read-only until host fsck. Returns EIO.
 */
static int fail64(void)
{
	if (ext2_writable64) {
		ext2_writable64 = 0;
		ext2_failed64 = 1;
		put16(ext2_super64 + 58, EXT2_STATE_ERRORS64);
		(void) write_super64();
	}
	return -5;
}

/* Callers range-check `block` first (pointer_valid64, group64). */
static int read_block64(uint32_t block, uint8_t *buffer)
{
	return block64_slice_read(&ext2_slice64, (uint64_t) block * EXT2_SECTORS64,
		EXT2_SECTORS64, buffer) != 0 ? -5 : 0;
}

/* Under ext2_mutex64, keep clean metadata across readdir, stat and exec.
 * Block zero holds the superblock and never enters this cache. Keep file
 * contents on the direct path so sequential reads cannot evict metadata.
 */
#define EXT2_METADATA_SLOTS64 16U
static uint32_t metadata_tags64[EXT2_METADATA_SLOTS64];
static uint8_t metadata_blocks64[EXT2_METADATA_SLOTS64][EXT2_BLOCK64];
static unsigned int metadata_next64;

static int read_metadata64(uint32_t block, uint8_t *buffer)
{
	unsigned int slot = metadata_next64;

	if (!block) { return -5; }
	for (unsigned int i = 0; i < EXT2_METADATA_SLOTS64; i++) {
		if (metadata_tags64[i] == block) {
			memcpy(buffer, metadata_blocks64[i], EXT2_BLOCK64);
			return 0;
		}
	}
	if (read_block64(block, buffer) != 0) { return -5; }
	memcpy(metadata_blocks64[slot], buffer, EXT2_BLOCK64);
	metadata_tags64[slot] = block;
	metadata_next64 = (slot + 1) % EXT2_METADATA_SLOTS64;
	return 0;
}

/* Hard-linked applets share physical blocks. Cache only exec reads, with
 * one slot per block modulo the capacity. The sole mount owns this optional
 * MiB for its lifetime. Ordinary reads still go through the device.
 */
#define EXT2_EXEC_SLOTS64 256U
static uint32_t exec_tags64[EXT2_EXEC_SLOTS64];
static uint8_t (*exec_blocks64)[EXT2_BLOCK64];

static int read_exec64(uint32_t block, uint8_t *buffer)
{
	unsigned int slot = block % EXT2_EXEC_SLOTS64;

	if (exec_blocks64 == NULL) { return read_block64(block, buffer); }
	if (exec_tags64[slot] == block) {
		memcpy(buffer, exec_blocks64[slot], EXT2_BLOCK64);
		return 0;
	}
	if (read_block64(block, buffer) != 0) { return -5; }
	memcpy(exec_blocks64[slot], buffer, EXT2_BLOCK64);
	exec_tags64[slot] = block;
	return 0;
}

static int write_block64(uint32_t block, const uint8_t *buffer)
{
	int status = writable_status64();

	if (status != 0) { return status; }
	/* Invalidate before I/O, including partial failures and block reuse. */
	for (unsigned int i = 0; i < EXT2_METADATA_SLOTS64; i++) {
		if (metadata_tags64[i] == block) { metadata_tags64[i] = 0; }
	}
	if (exec_tags64[block % EXT2_EXEC_SLOTS64] == block) {
		exec_tags64[block % EXT2_EXEC_SLOTS64] = 0;
	}
	return block64_slice_write(&ext2_slice64, (uint64_t) block * EXT2_SECTORS64,
		EXT2_SECTORS64, buffer) == 0 ? 0 : fail64();
}

/* File data and indirect blocks never overlap the superblock or descriptors. */
static int pointer_valid64(uint32_t block)
{
	return block == 0 || (block >= ext2_first_free64 && block < ext2_blocks64);
}

/* Load group `group`'s descriptor block into ext2_meta64 and check where its
 * bitmaps and inode table lie. Caller holds the mutex.
 */
static int group64(uint32_t group, uint8_t **out)
{
	uint32_t table_blocks = ext2_inodes_per_group64 / EXT2_INODES_PER_BLOCK64;
	uint8_t *descriptor;
	uint32_t table;
	/* Descriptors follow the superblock block; 128 of 32 bytes per block. */
	int status = read_metadata64(1 + group / 128, ext2_meta64);

	if (status != 0) { return status; }
	descriptor = ext2_meta64 + (group % 128) * 32;
	table = le32(descriptor + 8);
	if (le32(descriptor) == 0 || !pointer_valid64(le32(descriptor)) ||
		le32(descriptor + 4) == 0 || !pointer_valid64(le32(descriptor + 4)) ||
		table < ext2_first_free64 || table > ext2_blocks64 ||
		table_blocks > ext2_blocks64 - table) { return -5; }
	*out = descriptor;
	return 0;
}

/* Store the descriptor block group64() loaded and the superblock after a
 * count change of `delta` at descriptor/superblock offsets.
 */
static int count64(uint32_t group, uint8_t *descriptor, int inode, int delta)
{
	uint8_t *total = ext2_super64 + (inode ? 16 : 12);
	int status;

	put16(descriptor + (inode ? 14 : 12), (uint16_t) (le16(descriptor + (inode ? 14 : 12)) + delta));
	put32(total, le32(total) + (uint32_t) delta);
	status = write_block64(1 + group / 128, ext2_meta64);
	return status == 0 && write_super64() != 0 ? fail64() : status;
}

/* Whether a sparse_super group carries a superblock backup: 0, 1 and powers
 * of 3, 5 and 7.
 */
static int backup64(uint32_t group)
{
	if (group <= 1) { return 1; }
	for (uint64_t base = 3; base <= 7; base += 2) {
		uint64_t power = base;

		while (power < group) { power *= base; }
		if (power == group) { return 1; }
	}
	return 0;
}

/* Whether `block` of `group` is its metadata: backup, bitmaps or table. */
static int reserved64(const uint8_t *descriptor, uint32_t group, uint32_t block)
{
	uint32_t table = le32(descriptor + 8);

	if (backup64(group) && block - group * EXT2_GROUP_BLOCKS64 < ext2_first_free64) { return 1; }
	return block == le32(descriptor) || block == le32(descriptor + 4) ||
		(block >= table && block - table < ext2_inodes_per_group64 / EXT2_INODES_PER_BLOCK64);
}

/* Take the first free block (or inode) from the bitmaps: bitmap, then
 * descriptor and superblock counts. 0, ENOSPC, EROFS or EIO; a bitmap that
 * offers metadata or a reserved inode is corruption (EIO).
 */
static int alloc64(int inode, uint32_t *out)
{
	for (uint32_t group = 0; group < ext2_groups64; group++) {
		uint32_t limit = inode ? ext2_inodes_per_group64 : ext2_blocks64 - group * EXT2_GROUP_BLOCKS64;
		uint32_t bit, number, bitmap;
		uint8_t *descriptor;
		int status = group64(group, &descriptor);

		if (status != 0) { return status; }
		if (le16(descriptor + (inode ? 14 : 12)) == 0) { continue; }
		bitmap = le32(descriptor + (inode ? 4 : 0));
		status = read_block64(bitmap, ext2_bitmap64);
		if (status != 0) { return status; }
		if (limit > EXT2_GROUP_BLOCKS64) { limit = EXT2_GROUP_BLOCKS64; }
		for (bit = 0; bit < limit && (ext2_bitmap64[bit / 8] >> (bit % 8) & 1); bit++) {}
		/* A free count over an all-used bitmap: try the next group. */
		if (bit == limit) { continue; }
		number = inode ? group * ext2_inodes_per_group64 + bit + 1 :
			group * EXT2_GROUP_BLOCKS64 + bit;
		if (inode ? number < ext2_first_ino64 : reserved64(descriptor, group, number)) {
			return -5;
		}
		ext2_bitmap64[bit / 8] |= (uint8_t) (1U << (bit % 8));
		status = write_block64(bitmap, ext2_bitmap64);
		if (status == 0) { status = count64(group, descriptor, inode, -1); }
		if (status == 0) { *out = number; }
		return status;
	}
	return -28;
}

/* Return a block (or inode) to the bitmaps after its last pointer is gone.
 * Freeing a free or reserved one is corruption and fails the volume.
 */
static int free64(int inode, uint32_t number)
{
	uint32_t per_group = inode ? ext2_inodes_per_group64 : EXT2_GROUP_BLOCKS64;
	uint32_t index = inode ? number - 1 : number;
	uint32_t group = index / per_group, bit = index % per_group;
	uint8_t *descriptor;
	int status;

	if (inode ? number < ext2_first_ino64 || number > ext2_inodes64 :
		number == 0 || !pointer_valid64(number)) { return fail64(); }
	status = group64(group, &descriptor);
	if (status == 0 && !inode && reserved64(descriptor, group, number)) { return fail64(); }
	if (status == 0) { status = read_block64(le32(descriptor + (inode ? 4 : 0)), ext2_bitmap64); }
	if (status != 0) { return status; }
	if (!(ext2_bitmap64[bit / 8] >> (bit % 8) & 1)) { return fail64(); }
	ext2_bitmap64[bit / 8] &= (uint8_t) ~(1U << (bit % 8));
	status = write_block64(le32(descriptor + (inode ? 4 : 0)), ext2_bitmap64);
	return status == 0 ? count64(group, descriptor, inode, 1) : status;
}

/* Load inode `ino`'s table block into ext2_meta64: *raw is the inode and
 * *block the table block holding it.
 */
static int inode_raw64(uint32_t ino, uint8_t **raw, uint32_t *block)
{
	uint32_t index = (ino - 1) % ext2_inodes_per_group64;
	uint8_t *descriptor;
	int status;

	if (ino == 0 || ino > ext2_inodes64) { return -5; }
	status = group64((ino - 1) / ext2_inodes_per_group64, &descriptor);
	if (status != 0) { return status; }
	*block = le32(descriptor + 8) + index / EXT2_INODES_PER_BLOCK64;
	*raw = ext2_meta64 + (index % EXT2_INODES_PER_BLOCK64) * EXT2_INODE_SIZE64;
	return read_metadata64(*block, ext2_meta64);
}

/* Caller holds the mutex. */
static int read_inode64(uint32_t ino, struct EXT2_INODE64 *inode)
{
	uint32_t block;
	uint8_t *raw;
	int status = inode_raw64(ino, &raw, &block);

	if (status != 0) { return status; }
	inode->ino = ino;
	inode->attr.mode = le16(raw);
	inode->attr.links = le16(raw + 26);
	inode->attr.uid = le16(raw + 2) | (uint32_t) le16(raw + 120) << 16;
	inode->attr.gid = le16(raw + 24) | (uint32_t) le16(raw + 122) << 16;
	inode->attr.accessed = (int32_t) le32(raw + 8);
	inode->attr.changed = (int32_t) le32(raw + 12);
	inode->attr.modified = (int32_t) le32(raw + 16);
	inode->sectors = le32(raw + 28);
	inode->size = le32(raw + 4);
	for (int i = 0; i < 15; i++) { inode->block[i] = le32(raw + 40 + i * 4); }
	switch (inode->attr.mode & EXT2_TYPE_MASK64) {
	case EXT2_REGULAR64:
		inode->size |= (uint64_t) le32(raw + 108) << 32;
		if (inode->size > EXT2_FILE_MAX64) { return -95; }
		break;
	case EXT2_DIRECTORY64:
		if (inode->size % EXT2_BLOCK64 != 0 || inode->size > EXT2_FILE_MAX64) { return -5; }
		break;
	default:
		/* Symlinks and special files wait for VFS support. */
		return -95;
	}
	/* Triple indirection is beyond EXT2_FILE_MAX64: never a silent hole. */
	return inode->block[14] != 0 ? -95 : 0;
}

/* Store the fields this driver owns. `fresh` first clears the rest (dtime,
 * generation) for a new or rolled-back inode.
 * NOTE: 128-byte inodes have signed 32-bit times, which end in 2038; reading
 * never updates the access time.
 */
static int write_inode64(const struct EXT2_INODE64 *inode, int fresh)
{
	uint32_t block;
	uint8_t *raw;
	int status = writable_status64();

	if (status == 0) { status = inode_raw64(inode->ino, &raw, &block); }
	if (status != 0) { return status; }
	if (fresh) { memset(raw, 0, EXT2_INODE_SIZE64); }
	put16(raw, (uint16_t) inode->attr.mode);
	put16(raw + 2, (uint16_t) inode->attr.uid);
	put16(raw + 120, (uint16_t) (inode->attr.uid >> 16));
	put16(raw + 24, (uint16_t) inode->attr.gid);
	put16(raw + 122, (uint16_t) (inode->attr.gid >> 16));
	put32(raw + 8, (uint32_t) inode->attr.accessed);
	put32(raw + 12, (uint32_t) inode->attr.changed);
	put32(raw + 16, (uint32_t) inode->attr.modified);
	put32(raw + 4, (uint32_t) inode->size);
	put16(raw + 26, (uint16_t) inode->attr.links);
	put32(raw + 28, inode->sectors);
	for (int i = 0; i < 15; i++) { put32(raw + 40 + i * 4, inode->block[i]); }
	if ((inode->attr.mode & EXT2_TYPE_MASK64) == EXT2_REGULAR64) {
		put32(raw + 108, (uint32_t) (inode->size >> 32));
	}
	return write_block64(block, ext2_meta64);
}

/* Make indirect block *pointer exist: 0 if it does or was just allocated
 * and zeroed on disk (the caller links it), 1 if absent and not `create`.
 */
static int ensure64(struct EXT2_INODE64 *inode, uint32_t *pointer, int create)
{
	int status;

	if (*pointer != 0) { return pointer_valid64(*pointer) ? 0 : -5; }
	if (!create) { return 1; }
	status = alloc64(0, pointer);
	if (status != 0) { return status; }
	status = write_block64(*pointer, ext2_zero64);
	if (status != 0) {
		(void) free64(0, *pointer);
		*pointer = 0;
		return status;
	}
	inode->sectors += EXT2_SECTORS64;
	return 0;
}

/* Find file block `index`'s pointer: inode->block[*slot] when *parent is 0,
 * else byte *slot of indirect block *parent, loaded in ext2_tree64[0]. With
 * `create`, missing indirect blocks are allocated and linked (a new single
 * block into the double block on disk; inode pointers only in memory).
 * Returns 1 for a missing indirect block without `create`.
 */
static int resolve64(struct EXT2_INODE64 *inode, uint32_t index, int create, uint32_t *parent,
	uint32_t *slot)
{
	int status;

	if (index < 12) {
		*parent = 0;
		*slot = index;
		return 0;
	}
	index -= 12;
	if (index < EXT2_POINTERS64) {
		status = ensure64(inode, &inode->block[12], create);
		*parent = inode->block[12];
	} else {
		uint8_t *entry = ext2_tree64[1] + (index - EXT2_POINTERS64) / EXT2_POINTERS64 * 4;
		uint32_t child;

		index = (index - EXT2_POINTERS64) % EXT2_POINTERS64;
		status = ensure64(inode, &inode->block[13], create);
		if (status == 0) { status = read_metadata64(inode->block[13], ext2_tree64[1]); }
		if (status != 0) { return status; }
		child = le32(entry);
		status = ensure64(inode, &child, create);
		if (status == 0 && le32(entry) == 0) {
			put32(entry, child);
			status = write_block64(inode->block[13], ext2_tree64[1]);
		}
		*parent = child;
	}
	if (status != 0) { return status; }
	*slot = index * 4;
	return read_metadata64(*parent, ext2_tree64[0]);
}

static uint32_t slot_get64(const struct EXT2_INODE64 *inode, uint32_t parent, uint32_t slot)
{
	return parent == 0 ? inode->block[slot] : le32(ext2_tree64[0] + slot);
}

/* Point a slot from resolve64() at `block`: an indirect block is stored now,
 * an inode slot with the inode.
 */
static int slot_set64(struct EXT2_INODE64 *inode, uint32_t parent, uint32_t slot, uint32_t block)
{
	if (parent == 0) {
		inode->block[slot] = block;
		return 0;
	}
	put32(ext2_tree64[0] + slot, block);
	return write_block64(parent, ext2_tree64[0]);
}

/* Block number holding file block `index`, or 0 for a hole. Caller holds the
 * mutex.
 */
static int map_block64(struct EXT2_INODE64 *inode, uint32_t index, uint32_t *block)
{
	uint32_t parent, slot;
	int status = resolve64(inode, index, 0, &parent, &slot);

	*block = 0;
	if (status == 1) { return 0; }
	if (status != 0) { return status; }
	*block = slot_get64(inode, parent, slot);
	return pointer_valid64(*block) ? 0 : -5;
}

/* Copy file bytes [offset, offset + size) clipped to EOF; holes read zeros.
 * Caller holds the mutex.
 */
static int64_t read_data64(struct EXT2_INODE64 *inode, uint8_t *out, size_t size,
	uint64_t offset, int executing)
{
	size_t done = 0;

	if (offset >= inode->size) { return 0; }
	if (size > inode->size - offset) { size = (size_t) (inode->size - offset); }
	while (done < size) {
		uint64_t position = offset + done;
		size_t within = (size_t) (position % EXT2_BLOCK64);
		size_t chunk = EXT2_BLOCK64 - within < size - done ? EXT2_BLOCK64 - within :
			size - done;
		uint32_t block;
		int status = map_block64(inode, (uint32_t) (position / EXT2_BLOCK64), &block);

		if (status == 0 && block != 0) {
			status = executing ? read_exec64(block, ext2_data64) :
				read_block64(block, ext2_data64);
		}
		if (status != 0) { return status; }
		if (block == 0) { memset(out + done, 0, chunk); }
		else { memcpy(out + done, ext2_data64 + within, chunk); }
		done += chunk;
	}
	return (int64_t) done;
}

/* Write file bytes at `offset` (caller checked the range), filling holes
 * with new blocks: bitmap, then data, then the pointer. The caller stores
 * the inode afterwards. Returns the bytes written, or the error if none.
 */
static int64_t write_data64(struct EXT2_INODE64 *inode, const uint8_t *in, size_t size,
	uint64_t offset)
{
	size_t done = 0;
	int status = 0;

	while (done < size) {
		uint64_t position = offset + done;
		size_t within = (size_t) (position % EXT2_BLOCK64);
		size_t chunk = EXT2_BLOCK64 - within < size - done ? EXT2_BLOCK64 - within :
			size - done;
		uint32_t parent, slot, block;

		status = resolve64(inode, (uint32_t) (position / EXT2_BLOCK64), 1, &parent, &slot);
		if (status != 0) { break; }
		block = slot_get64(inode, parent, slot);
		if (!pointer_valid64(block)) {
			status = -5;
			break;
		}
		if (block == 0) {
			status = alloc64(0, &block);
			if (status != 0) { break; }
			/* A new block is zero outside the written bytes: no stale disk data. */
			memset(ext2_data64, 0, EXT2_BLOCK64);
			memcpy(ext2_data64 + within, in + done, chunk);
			status = write_block64(block, ext2_data64);
			if (status == 0) { status = slot_set64(inode, parent, slot, block); }
			if (status != 0) {
				(void) free64(0, block);
				break;
			}
			inode->sectors += EXT2_SECTORS64;
		} else {
			if (chunk < EXT2_BLOCK64) { status = read_block64(block, ext2_data64); }
			if (status == 0) {
				memcpy(ext2_data64 + within, in + done, chunk);
				status = write_block64(block, ext2_data64);
			}
			if (status != 0) { break; }
		}
		done += chunk;
		if (position + chunk > inode->size) { inode->size = position + chunk; }
	}
	return done > 0 ? (int64_t) done : status;
}

/* Free the subtree under `block` (depth 0: a data block), children first;
 * the caller already removed the pointer to it on disk. Counts freed blocks.
 */
static int release64(uint32_t block, int depth, uint32_t *freed)
{
	int status = 0;

	if (block == 0) { return 0; }
	if (!pointer_valid64(block)) { return -5; }
	if (depth > 0) {
		uint8_t *table = ext2_old64[depth - 1];

		status = read_block64(block, table);
		for (uint32_t i = 0; i < EXT2_POINTERS64 && status == 0; i++) {
			status = release64(le32(table + i * 4), depth - 1, freed);
		}
	}
	if (status == 0) { status = free64(0, block); }
	if (status == 0) { (*freed)++; }
	return status;
}

/* Cut indirect block `block` (children at `depth` - 1) after its first `keep`
 * entries: store the shortened block, then free what it pointed to.
 */
static int trim64(uint32_t block, int depth, uint32_t keep, uint32_t *freed)
{
	uint8_t *table = ext2_tree64[depth - 1], *old = ext2_old64[depth - 1];
	int status = pointer_valid64(block) ? read_block64(block, table) : -5;

	if (status != 0) { return status; }
	memcpy(old, table, EXT2_BLOCK64);
	memset(table + keep * 4, 0, (EXT2_POINTERS64 - keep) * 4);
	status = write_block64(block, table);
	for (uint32_t i = keep; i < EXT2_POINTERS64 && status == 0; i++) {
		status = release64(le32(old + i * 4), depth - 1, freed);
	}
	return status;
}

/* Resize a regular file. Shrinking zeroes the cut tail of the last block,
 * so later growth reads zeros, then frees whole blocks: indirect entries
 * first, then inode pointers (inode stored before the bitmaps).
 */
static int truncate_locked64(struct EXT2_INODE64 *inode, uint64_t size)
{
	uint32_t keep = (uint32_t) ((size + EXT2_BLOCK64 - 1) / EXT2_BLOCK64), freed = 0;
	uint32_t cut[14] = {0};
	int status = 0;

	if (size >= inode->size) {
		inode->size = size;
		return write_inode64(inode, 0);
	}
	if (size % EXT2_BLOCK64 != 0) {
		uint32_t block;

		status = map_block64(inode, keep - 1, &block);
		if (status == 0 && block != 0) {
			status = read_block64(block, ext2_data64);
			memset(ext2_data64 + size % EXT2_BLOCK64, 0, EXT2_BLOCK64 - size % EXT2_BLOCK64);
			if (status == 0) { status = write_block64(block, ext2_data64); }
		}
	}
	if (status == 0 && keep > 12 && keep < 12 + EXT2_POINTERS64 && inode->block[12] != 0) {
		status = trim64(inode->block[12], 1, keep - 12, &freed);
	}
	if (status == 0 && keep > 12 + EXT2_POINTERS64 && inode->block[13] != 0) {
		uint32_t index = keep - 12 - EXT2_POINTERS64;
		uint32_t child = index / EXT2_POINTERS64;

		status = pointer_valid64(inode->block[13]) ?
			read_metadata64(inode->block[13], ext2_tree64[1]) : -5;
		if (status == 0 && index % EXT2_POINTERS64 != 0 && le32(ext2_tree64[1] + child * 4)) {
			status = trim64(le32(ext2_tree64[1] + child * 4), 1, index % EXT2_POINTERS64,
				&freed);
		}
		child += index % EXT2_POINTERS64 != 0;
		if (status == 0 && child < EXT2_POINTERS64) {
			status = trim64(inode->block[13], 2, child, &freed);
		}
	}
	/* Unlink whole subtrees from the inode; free them once it is stored. */
	for (uint32_t i = keep; i < 12; i++) { cut[i] = inode->block[i]; }
	if (keep <= 12) { cut[12] = inode->block[12]; }
	if (keep <= 12 + EXT2_POINTERS64) { cut[13] = inode->block[13]; }
	if (status == 0) {
		for (uint32_t i = 0; i < 14; i++) { inode->block[i] = cut[i] != 0 ? 0 : inode->block[i]; }
		inode->size = size;
		status = write_inode64(inode, 0);
	}
	for (uint32_t i = 0; i < 14 && status == 0; i++) {
		status = release64(cut[i], i < 12 ? 0 : (int) i - 11, &freed);
	}
	inode->sectors -= freed * EXT2_SECTORS64;
	return freed != 0 && write_inode64(inode, 0) != 0 ? -5 : status;
}

/* Validate the record at `offset` of a directory block. */
static int record_valid64(const uint8_t *block, uint32_t offset)
{
	const uint8_t *record = block + offset;
	if (offset > EXT2_BLOCK64 - 8) { return 0; }
	uint16_t span = le16(record + 4);

	/* name_len + 8 <= span also keeps every step at least 8 bytes. */
	return span % 4 == 0 && span <= EXT2_BLOCK64 - offset && record[6] + 8U <= span &&
		le32(record) <= ext2_inodes64;
}

static int dot64(const uint8_t *record)
{
	return (record[6] == 1 || (record[6] == 2 && record[9] == '.')) && record[8] == '.';
}

/* Find `name` in directory inode `dir`, or with NULL any entry but "." and
 * "..". place->ino is 0 when there is none. Caller holds the mutex.
 */
static int find_after64(uint32_t dir, const char *name, struct EXT2_PLACE64 *place,
	uint32_t start, uint32_t *next)
{
	struct EXT2_INODE64 inode;
	size_t length = name != NULL ? strlen(name) : 0;
	int status = read_inode64(dir, &inode);

	if (status != 0) { return status; }
	place->ino = 0;
	/* Unlink can merge records across the cursor. Revalidate from the
	 * beginning of its block, even for a position returned by seek.
	 */
	for (uint32_t index = start / EXT2_BLOCK64; index < inode.size / EXT2_BLOCK64; index++) {
		uint32_t block, previous = 0;

		status = map_block64(&inode, index, &block);
		/* A directory has no holes. */
		if (status == 0) { status = block == 0 ? -5 : read_metadata64(block, ext2_data64); }
		if (status != 0) { return status; }
		for (uint32_t offset = 0; offset < EXT2_BLOCK64; offset += le16(ext2_data64 + offset + 4)) {
			const uint8_t *record = ext2_data64 + offset;

			if (!record_valid64(ext2_data64, offset)) { return -5; }
			uint32_t position = index * EXT2_BLOCK64 + offset;

			if (position >= start && le32(record) != 0 && (name != NULL ? record[6] == length &&
				memcmp(record + 8, name, length) == 0 : !dot64(record))) {
				if (next != NULL) { *next = position + le16(record + 4); }
				*place = (struct EXT2_PLACE64) {le32(record), block, offset, previous};
				return 0;
			}
			previous = offset;
		}
	}
	return 0;
}

static int find_entry64(uint32_t dir, const char *name, struct EXT2_PLACE64 *place)
{
	return find_after64(dir, name, place, 0, NULL);
}

/* Directory entry file type, when the FILETYPE feature stores one; without
 * it the byte is the high half of the name length.
 */
static uint8_t entry_type64(uint32_t mode)
{
	if (!(le32(ext2_super64 + 96) & 2U)) { return 0; }
	return (mode & EXT2_TYPE_MASK64) == EXT2_DIRECTORY64 ? 2 : 1;
}

/* Point the record find_entry64() found at `ino`. */
static int set_entry64(const struct EXT2_PLACE64 *place, uint32_t ino, uint8_t type)
{
	int status = read_block64(place->block, ext2_data64);

	if (status != 0) { return status; }
	put32(ext2_data64 + place->offset, ino);
	ext2_data64[place->offset + 7] = type;
	return write_block64(place->block, ext2_data64);
}

/* Drop the record find_entry64() found: the record before absorbs it, or a
 * block's first record just loses its inode.
 */
static int remove_entry64(const struct EXT2_PLACE64 *place)
{
	uint8_t *record = ext2_data64 + place->offset, *before = ext2_data64 + place->previous;
	int status = read_block64(place->block, ext2_data64);

	if (status != 0) { return status; }
	if (place->previous == place->offset) {
		put32(record, 0);
	} else {
		put16(before + 4, (uint16_t) (le16(before + 4) + le16(record + 4)));
	}
	return write_block64(place->block, ext2_data64);
}

/* Add `name` -> `ino` to directory `dir` (the caller checked the name is
 * absent): into the first record with room, else into a new last block.
 */
static int add_entry64(uint32_t dir, const char *name, uint32_t ino, uint8_t type)
{
	struct EXT2_INODE64 inode;
	uint8_t length = (uint8_t) strlen(name);
	uint32_t need = (8U + length + 3U) & ~3U, parent, slot, block = 0;
	int status = read_inode64(dir, &inode), stored;

	for (uint32_t index = 0; status == 0 && index < inode.size / EXT2_BLOCK64; index++) {
		status = map_block64(&inode, index, &block);
		if (status == 0) { status = block == 0 ? -5 : read_metadata64(block, ext2_data64); }
		for (uint32_t offset = 0; status == 0 && offset < EXT2_BLOCK64;
			offset += le16(ext2_data64 + offset + 4)) {
			uint8_t *record = ext2_data64 + offset, *entry;
			uint32_t span = le16(record + 4);
			uint32_t used = le32(record) != 0 ? (8U + record[6] + 3U) & ~3U : 0;

			if (!record_valid64(ext2_data64, offset)) { return -5; }
			if (span - used < need) { continue; }
			entry = record + used;
			if (used != 0) { put16(record + 4, (uint16_t) used); }
			put32(entry, ino);
			put16(entry + 4, (uint16_t) (span - used));
			entry[6] = length;
			entry[7] = type;
			memcpy(entry + 8, name, length);
			return write_block64(block, ext2_data64);
		}
	}
	if (status != 0) { return status; }
	if (inode.size + EXT2_BLOCK64 > EXT2_FILE_MAX64) { return -28; }
	status = resolve64(&inode, (uint32_t) (inode.size / EXT2_BLOCK64), 1, &parent, &slot);
	if (status == 0) { status = alloc64(0, &block); }
	if (status == 0) {
		memset(ext2_data64, 0, EXT2_BLOCK64);
		put32(ext2_data64, ino);
		put16(ext2_data64 + 4, EXT2_BLOCK64);
		ext2_data64[6] = length;
		ext2_data64[7] = type;
		memcpy(ext2_data64 + 8, name, length);
		status = write_block64(block, ext2_data64);
		if (status == 0) { status = slot_set64(&inode, parent, slot, block); }
		if (status != 0) {
			(void) free64(0, block);
		} else {
			inode.size += EXT2_BLOCK64;
			inode.sectors += EXT2_SECTORS64;
		}
	}
	/* Also keeps an indirect block resolve64() linked before a failure. */
	stored = write_inode64(&inode, 0);
	return status != 0 ? status : stored;
}

/* A name in directory `ino` came or went. */
static int touch64(uint32_t ino)
{
	struct EXT2_INODE64 inode;
	int status = read_inode64(ino, &inode);

	if (status != 0) { return status; }
	inode.attr.modified = inode.attr.changed = unix_seconds64();
	return write_inode64(&inode, 0);
}

/* Make an empty regular file `name` in directory `dir`: inode bit, inode,
 * then entry. A failed entry unwinds the inode, then its bit; on a failed
 * volume both stay for host fsck.
 */
static int create64(uint32_t dir, const char *name, uint32_t mode, uint32_t *ino)
{
	struct EXT2_INODE64 inode = {0}, up;
	int status = read_inode64(dir, &up);

	if (status == 0) { status = vfs_permit64(&up.attr, VFS_WRITE64 | VFS_EXEC64); }
	if (status != 0) { return status; }
	vfs_attr_new64(&inode.attr, &up.attr, EXT2_REGULAR64 | mode);
	status = alloc64(1, &inode.ino);
	if (status != 0) { return status; }
	status = write_inode64(&inode, 1);
	if (status == 0) {
		status = add_entry64(dir, name, inode.ino, entry_type64(EXT2_REGULAR64));
	}
	if (status != 0) {
		inode.attr = (struct VFS_ATTR64) {0};
		if (write_inode64(&inode, 1) == 0) { (void) free64(1, inode.ino); }
		return status;
	}
	*ino = inode.ino;
	return touch64(dir);
}

/* Add `delta` to inode `ino`'s link count and store it in *inode. A name
 * never comes back to an inode that lost its last one (ENOENT).
 */
static int relink64(uint32_t ino, int delta, struct EXT2_INODE64 *inode)
{
	int status = read_inode64(ino, inode);

	if (status != 0) { return status; }
	if (delta > 0 && inode->attr.links == 0) { return -2; }
	if (delta > 0 && inode->attr.links >= EXT2_LINK_MAX64) { return -31; }
	if (delta < 0 && inode->attr.links == 0) { return -5; }
	inode->attr.links += (uint32_t) delta;
	inode->attr.changed = unix_seconds64();
	return write_inode64(inode, 0);
}

/* Directory count in the descriptor of `ino`'s group; e2fsck checks it. */
static int dirs64(uint32_t ino, int delta)
{
	uint32_t group = (ino - 1) / ext2_inodes_per_group64;
	uint8_t *descriptor;
	int status = group64(group, &descriptor);

	if (status != 0) { return status; }
	put16(descriptor + 16, (uint16_t) (le16(descriptor + 16) + delta));
	return write_block64(1 + group / 128, ext2_meta64);
}

/* Free an inode with no name and no node left: blocks, the inode, its bit. */
static int destroy64(struct EXT2_INODE64 *inode)
{
	int directory = (inode->attr.mode & EXT2_TYPE_MASK64) == EXT2_DIRECTORY64;
	int status = truncate_locked64(inode, 0);

	if (status == 0) {
		inode->attr = (struct VFS_ATTR64) {0};
		status = write_inode64(inode, 1);
	}
	if (status == 0) { status = free64(1, inode->ino); }
	return status == 0 && directory ? dirs64(inode->ino, -1) : status;
}

/* Whether a node names `ino`: an open file, a working directory or a walk. */
static int busy64(uint32_t ino)
{
	int busy = 0;
	uint64_t irq = platform_irq_save64();

	for (size_t i = 0; i < EXT2_NODES64; i++) {
		if (ext2_nodes64[i].node.references != 0 && ext2_nodes64[i].ino == ino) { busy = 1; }
	}
	platform_irq_restore64(irq);
	return busy;
}

/* A file lost a name: free it once it has none and no node names it,
 * else leave it to reap64().
 */
static int drop64(struct EXT2_INODE64 *inode)
{
	if (inode->attr.links != 0) { return 0; }
	if (!busy64(inode->ino)) { return destroy64(inode); }
	for (size_t i = 0;; i++) {
		if (ext2_orphans64[i] == 0) {
			ext2_orphans64[i] = inode->ino;
			return 0;
		}
	}
}

/* Free the orphans no node names any more, or all of them at shutdown. A
 * failed volume keeps them for host fsck.
 */
static void reap64(int all)
{
	for (size_t i = 0; i < EXT2_NODES64 + 1 && writable_status64() == 0; i++) {
		struct EXT2_INODE64 inode;
		uint32_t ino = ext2_orphans64[i];

		if (ino == 0 || (!all && busy64(ino))) { continue; }
		ext2_orphans64[i] = 0;
		if (read_inode64(ino, &inode) != 0 || destroy64(&inode) != 0) { (void) fail64(); }
	}
}

/* Every operation after the mount: take the mutex, then reap, since a node
 * is released where nothing may sleep.
 */
static int lock64(void)
{
	if (mutex64_lock(&ext2_mutex64) != 0) { return -5; }
	reap64(0);
	return 0;
}

static struct EXT2_NODE64 *node_for64(uint32_t ino, uint32_t mode)
{
	struct EXT2_NODE64 *found = NULL;
	uint64_t irq = platform_irq_save64();

	for (size_t i = 0; i < EXT2_NODES64 && found == NULL; i++) {
		if (ext2_nodes64[i].node.references == 0) { found = &ext2_nodes64[i]; }
	}
	if (found != NULL) { found->node.references = 1; }
	platform_irq_restore64(irq);
	if (found == NULL) { return NULL; }
	found->node.type = (mode & EXT2_TYPE_MASK64) == EXT2_DIRECTORY64 ? VFS_NODE_DIR64 :
		VFS_NODE_FILE64;
	found->node.identity = EXT2_IDENTITY64 | ino;
	found->node.mount = &ext2_mount64;
	found->node.ops = &ext2_ops64;
	found->ino = ino;
	return found;
}

/* Resolve `name` in `dir` to a new node reference: 0, ENOENT, ENFILE, or a
 * read/format error.
 */
static int lookup_locked64(struct VFS_NODE64 *dir, const char *name, struct EXT2_NODE64 **out)
{
	struct EXT2_INODE64 inode;
	struct EXT2_PLACE64 place;
	int status = find_entry64(((struct EXT2_NODE64 *) dir)->ino, name, &place);

	if (status == 0 && place.ino == 0) { status = -2; }
	if (status == 0) { status = read_inode64(place.ino, &inode); }
	if (status == 0 && (*out = node_for64(place.ino, inode.attr.mode)) == NULL) { status = -23; }
	return status;
}

static int ext2_readdir64(struct VFS_NODE64 *dir, uint64_t pos,
	struct UNIX_DIRENT64 *entry)
{
	struct EXT2_PLACE64 place;
	struct EXT2_INODE64 inode;
	uint32_t next;
	int status;

	if (pos >= EXT2_FILE_MAX64) { return 0; }
	if (lock64() != 0) { return -5; }
	status = find_after64(((struct EXT2_NODE64 *) dir)->ino, NULL, &place, (uint32_t) pos, &next);
	if (status == 0 && place.ino != 0) {
		const uint8_t *record = ext2_data64 + place.offset;
		size_t length = record[6];

		memcpy(entry->name, record + 8, length);
		entry->name[length] = '\0';
		if (length == 0 || strlen(entry->name) != length) { status = -5; }
		else { status = read_inode64(place.ino, &inode); }
		if (status == 0) {
			entry->type = inode.attr.mode & UNIX64_S_IFMT;
			entry->inode = EXT2_IDENTITY64 | place.ino;
			entry->next = next;
			status = 1;
		}
	}
	(void) mutex64_unlock(&ext2_mutex64);
	return status;
}

static int ext2_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out)
{
	struct EXT2_NODE64 *node;
	int status;

	if (lock64() != 0) { return -5; }
	status = lookup_locked64(dir, name, &node);
	(void) mutex64_unlock(&ext2_mutex64);
	if (status == 0) { *out = &node->node; }
	return status;
}

static int ext2_stat64(struct VFS_NODE64 *node, struct FILE_INFO64 *info)
{
	struct EXT2_INODE64 inode;
	int status, writable;

	if (lock64() != 0) { return -5; }
	status = read_inode64(((struct EXT2_NODE64 *) node)->ino, &inode);
	writable = ext2_writable64;
	(void) mutex64_unlock(&ext2_mutex64);
	if (status != 0) { return status; }
	*info = (struct FILE_INFO64) {
		.identity64 = node->identity,
		.size64 = (uint32_t) inode.size,
		.flags64 = (writable ? 0 : FILE_READONLY64 | FILE_VOLUME_READONLY64) |
			(node->type == VFS_NODE_DIR64 ? FILE_DIRECTORY64 : 0),
	};
	return 0;
}

static int ext2_attr64(struct VFS_NODE64 *node, struct VFS_ATTR64 *attr)
{
	struct EXT2_INODE64 inode;
	int status = lock64();

	if (status != 0) { return status; }
	status = read_inode64(((struct EXT2_NODE64 *) node)->ino, &inode);
	(void) mutex64_unlock(&ext2_mutex64);
	if (status == 0) { *attr = inode.attr; }
	return status;
}

static int ext2_change_attr64(struct VFS_NODE64 *node, uint32_t mode, uint32_t uid,
	uint32_t gid)
{
	struct EXT2_INODE64 inode;
	int status = lock64();

	if (status != 0) { return status; }
	status = writable_status64();
	if (status == 0) { status = read_inode64(((struct EXT2_NODE64 *) node)->ino, &inode); }
	if (status == 0) { status = vfs_attr_change64(&inode.attr, mode, uid, gid); }
	if (status == 0) { status = write_inode64(&inode, 0); }
	(void) mutex64_unlock(&ext2_mutex64);
	return status;
}

static int ext2_open64(struct VFS_NODE64 *dir, const char *name, unsigned int flags,
	struct UNIX_FILE64 *file)
{
	struct EXT2_NODE64 *node = NULL;
	uint32_t mode = flags >> 16;
	struct EXT2_INODE64 inode;
	int status;

	flags &= 0xffff;
	if ((flags & ~31U) || ((flags & 3U) && !(flags & FILE_WRITING64)) ||
		((flags & FD64_OPEN_EXCL) && !(flags & FILE_CREATE64))) { return -22; }
	if (lock64() != 0) { return -5; }
	status = lookup_locked64(dir, name, &node);
	if (status == -2 && (flags & FILE_CREATE64)) {
		uint32_t ino;

		status = writable_status64();
		if (status == 0) { status = create64(((struct EXT2_NODE64 *) dir)->ino, name, mode, &ino); }
		if (status == 0 && (node = node_for64(ino, EXT2_REGULAR64)) == NULL) {
			status = -23;
		}
	} else if (status == 0) {
		status = flags & FD64_OPEN_EXCL ? -17 : node->node.type == VFS_NODE_DIR64 ? -21 :
			flags & FILE_WRITING64 ? writable_status64() : 0;
		if (status == 0) { status = read_inode64(node->ino, &inode); }
		if (status == 0) { status = vfs_permit_open64(&inode.attr, file, flags); }
		if (status == 0 && (flags & FILE_TRUNCATE64)) {
			vfs_attr_written64(&inode.attr);
			status = truncate_locked64(&inode, 0);
		}
		if (status != 0) { vfs_node_put64(&node->node); }
	}
	(void) mutex64_unlock(&ext2_mutex64);
	if (status != 0) { return status; }
	/* Each open owns a distinct node, even for the same inode. */
	node->executing = flags & FD64_OPEN_EXEC64;
	file->node = &node->node;
	file->ops = &ext2_file_ops64;
	file->offset = 0;
	return 0;
}

static uint32_t ino64(struct VFS_NODE64 *node)
{
	return ((struct EXT2_NODE64 *) node)->ino;
}

/* Whether `inode` may lose its name to rmdir (`directory`) or unlink:
 * ENOTDIR, EISDIR, ENOTEMPTY, or EBUSY for a directory a node still names.
 */
static int removable64(const struct EXT2_INODE64 *inode, int directory)
{
	struct EXT2_PLACE64 any;
	int status;

	if (((inode->attr.mode & EXT2_TYPE_MASK64) == EXT2_DIRECTORY64) != directory) {
		return directory ? -20 : -21;
	}
	if (!directory) { return 0; }
	status = find_entry64(inode->ino, NULL, &any);
	if (status == 0 && any.ino != 0) { status = -39; }
	return status == 0 && busy64(inode->ino) ? -16 : status;
}

/* EINVAL when directory `dir` is `ino` or lies below it. */
static int below64(uint32_t dir, uint32_t ino)
{
	struct EXT2_PLACE64 up;

	/* Each step climbs a level; a ".." cycle is corruption. */
	for (uint32_t steps = 0; steps < ext2_inodes64; steps++) {
		int status;

		if (dir == ino) { return -22; }
		if (dir == EXT2_ROOT_INO64) { return 0; }
		status = find_entry64(dir, "..", &up);
		if (status != 0) { return status; }
		if (up.ino == 0) { return -5; }
		dir = up.ino;
	}
	return -5;
}

/* Counts go up before a name appears and down after it is gone, and an
 * inode is freed only after its last name: a failed write leaves a leak
 * or, mid-rename, a second name for host fsck to count, never a name on a
 * free inode. ENOSPC and EMLINK unwind; a failure after the first name
 * change fails the volume.
 */
static int mkdir_locked64(uint32_t parent, const char *name, uint32_t mode)
{
	struct EXT2_INODE64 inode = {
		.sectors = EXT2_SECTORS64,
		.size = EXT2_BLOCK64,
	};
	struct EXT2_INODE64 up;
	struct EXT2_PLACE64 place;
	uint8_t type = entry_type64(EXT2_DIRECTORY64);
	int status = writable_status64();

	if (status == 0) { status = find_entry64(parent, name, &place); }
	if (status == 0 && place.ino != 0) { status = -17; }
	if (status == 0) { status = read_inode64(parent, &up); }
	if (status == 0) { status = vfs_permit64(&up.attr, VFS_WRITE64 | VFS_EXEC64); }
	if (status == 0) { status = relink64(parent, 1, &up); }
	if (status != 0) { return status; }
	vfs_attr_new64(&inode.attr, &up.attr, EXT2_DIRECTORY64 | mode);
	inode.attr.links = 2;
	status = alloc64(1, &inode.ino);
	if (status == 0) {
		status = alloc64(0, &inode.block[0]);
		if (status != 0) { (void) free64(1, inode.ino); }
	}
	if (status == 0) {
		/* "." and "..", the block's only records. */
		memset(ext2_data64, 0, EXT2_BLOCK64);
		put32(ext2_data64, inode.ino);
		put16(ext2_data64 + 4, 12);
		ext2_data64[6] = 1;
		ext2_data64[7] = type;
		ext2_data64[8] = '.';
		put32(ext2_data64 + 12, parent);
		put16(ext2_data64 + 16, EXT2_BLOCK64 - 12);
		ext2_data64[18] = 2;
		ext2_data64[19] = type;
		memcpy(ext2_data64 + 20, "..", 2);
		status = write_block64(inode.block[0], ext2_data64);
		if (status == 0) { status = write_inode64(&inode, 1); }
		if (status == 0) { status = dirs64(inode.ino, 1); }
		if (status == 0) {
			status = add_entry64(parent, name, inode.ino, type);
			if (status != 0) { (void) destroy64(&inode); }
		}
	}
	if (status != 0) {
		(void) relink64(parent, -1, &up);
	} else {
		status = touch64(parent);
	}
	return status;
}

static int remove_locked64(uint32_t parent, const char *name, int directory)
{
	struct EXT2_INODE64 inode, up;
	struct EXT2_PLACE64 place;
	int status = writable_status64();

	if (status == 0) { status = find_entry64(parent, name, &place); }
	if (status == 0 && place.ino == 0) { status = -2; }
	if (status == 0) { status = read_inode64(place.ino, &inode); }
	if (status == 0) { status = read_inode64(parent, &up); }
	if (status == 0) { status = vfs_may_remove64(&up.attr, &inode.attr); }
	if (status == 0) { status = removable64(&inode, directory); }
	if (status != 0) { return status; }
	status = remove_entry64(&place);
	if (status == 0 && directory) {
		status = relink64(parent, -1, &up);
		if (status == 0) { status = destroy64(&inode); }
	} else if (status == 0) {
		status = relink64(inode.ino, -1, &inode);
		if (status == 0) { status = drop64(&inode); }
	}
	if (status == 0) { status = touch64(parent); }
	return status != 0 ? fail64() : 0;
}

static int link_locked64(uint32_t ino, uint32_t parent, const char *name)
{
	struct EXT2_INODE64 inode, up;
	struct EXT2_PLACE64 place;
	int status = writable_status64();

	if (status == 0) { status = find_entry64(parent, name, &place); }
	if (status == 0 && place.ino != 0) { status = -17; }
	if (status == 0) { status = read_inode64(parent, &up); }
	if (status == 0) { status = vfs_permit64(&up.attr, VFS_WRITE64 | VFS_EXEC64); }
	if (status == 0) { status = relink64(ino, 1, &inode); }
	if (status != 0) { return status; }
	status = add_entry64(parent, name, ino, entry_type64(inode.attr.mode));
	if (status != 0) {
		(void) relink64(ino, -1, &inode);
	} else {
		status = touch64(parent);
	}
	return status;
}

/* The new name lands before the old one goes: a crash leaves two names,
 * never none. A moved directory's ".." and both parents' counts follow.
 */
static int rename_locked64(uint32_t from, const char *name, uint32_t into, const char *target)
{
	struct EXT2_INODE64 moved, old, up;
	struct EXT2_PLACE64 source, place;
	int status = writable_status64(), directory, grow;

	if (status == 0) { status = find_entry64(from, name, &source); }
	if (status == 0 && source.ino == 0) { status = -2; }
	if (status == 0) { status = read_inode64(source.ino, &moved); }
	if (status == 0) { status = read_inode64(from, &up); }
	if (status == 0) { status = vfs_may_remove64(&up.attr, &moved.attr); }
	if (status == 0) { status = read_inode64(into, &up); }
	if (status == 0) { status = vfs_permit64(&up.attr, VFS_WRITE64 | VFS_EXEC64); }
	if (status != 0) { return status; }
	directory = (moved.attr.mode & EXT2_TYPE_MASK64) == EXT2_DIRECTORY64;
	grow = directory && from != into;
	/* Its ".." is written. */
	if (grow) { status = vfs_permit64(&moved.attr, VFS_WRITE64); }
	if (status == 0 && grow) { status = below64(into, source.ino); }
	if (status == 0) { status = find_entry64(into, target, &place); }
	/* Another name of the same file: nothing to do. */
	if (status != 0 || place.ino == source.ino) { return status; }
	if (place.ino != 0) {
		status = read_inode64(place.ino, &old);
		if (status == 0) { status = vfs_may_remove64(&up.attr, &old.attr); }
		if (status == 0) { status = removable64(&old, directory); }
	}
	if (status == 0 && grow) { status = relink64(into, 1, &up); }
	if (status != 0) { return status; }
	status = place.ino != 0 ? set_entry64(&place, moved.ino, entry_type64(moved.attr.mode)) :
		add_entry64(into, target, moved.ino, entry_type64(moved.attr.mode));
	if (status != 0) {
		if (grow) { (void) relink64(into, -1, &up); }
		return status;
	}
	/* Adding may have split the record before the old name: find it again. */
	status = find_entry64(from, name, &source);
	if (status == 0) { status = source.ino == moved.ino ? remove_entry64(&source) : -5; }
	if (status == 0 && grow) {
		status = find_entry64(moved.ino, "..", &source);
		if (status == 0 && source.ino != from) { status = -5; }
		if (status == 0) { status = set_entry64(&source, into, entry_type64(moved.attr.mode)); }
		if (status == 0) { status = relink64(from, -1, &up); }
	}
	if (status == 0 && place.ino != 0 && directory) {
		/* The replaced directory's ".." counted in `into`. */
		status = relink64(into, -1, &up);
		if (status == 0) { status = destroy64(&old); }
	} else if (status == 0 && place.ino != 0) {
		status = relink64(old.ino, -1, &old);
		if (status == 0) { status = drop64(&old); }
	}
	if (status == 0) { status = touch64(from); }
	if (status == 0 && into != from) { status = touch64(into); }
	return status != 0 ? fail64() : 0;
}

static int ext2_mkdir64(struct VFS_NODE64 *dir, const char *name, uint32_t mode)
{
	int status = lock64();

	if (status != 0) { return status; }
	status = mkdir_locked64(ino64(dir), name, mode);
	(void) mutex64_unlock(&ext2_mutex64);
	return status;
}

static int ext2_remove64(struct VFS_NODE64 *dir, const char *name, int directory)
{
	int status = lock64();

	if (status != 0) { return status; }
	status = remove_locked64(ino64(dir), name, directory);
	(void) mutex64_unlock(&ext2_mutex64);
	return status;
}

static int ext2_link64(struct VFS_NODE64 *node, struct VFS_NODE64 *dir, const char *name)
{
	int status;

	if (node->type == VFS_NODE_DIR64) { return -1; }
	status = lock64();
	if (status != 0) { return status; }
	status = link_locked64(ino64(node), ino64(dir), name);
	(void) mutex64_unlock(&ext2_mutex64);
	return status;
}

static int ext2_rename64(struct VFS_NODE64 *dir, const char *name, struct VFS_NODE64 *to,
	const char *target)
{
	int status = lock64();

	if (status != 0) { return status; }
	status = rename_locked64(ino64(dir), name, ino64(to), target);
	(void) mutex64_unlock(&ext2_mutex64);
	return status;
}

static int64_t read_file64(struct UNIX_FILE64 *file, void *buffer, size_t size,
	int64_t offset)
{
	struct EXT2_NODE64 *node = (struct EXT2_NODE64 *) file->node;
	struct EXT2_INODE64 inode;
	int64_t result;

	if (lock64() != 0) { return -5; }
	result = read_inode64(node->ino, &inode);
	if (result == 0) {
		result = read_data64(&inode, buffer, size, (uint64_t) offset, node->executing);
	}
	(void) mutex64_unlock(&ext2_mutex64);
	return result;
}

/* EFBIG for any byte past EXT2_FILE_MAX64. Data written before a failure is
 * reported as a short count; the inode is stored even then, keeping every
 * block it now owns.
 */
static int64_t write_file64(struct UNIX_FILE64 *file, const void *buffer, size_t size,
	int64_t offset)
{
	struct EXT2_INODE64 inode;
	int64_t result;
	int status;

	if (size == 0) { return 0; }
	if (offset < 0) { return -22; }
	if ((uint64_t) offset >= EXT2_FILE_MAX64 || size > EXT2_FILE_MAX64 - (uint64_t) offset) {
		return -27;
	}
	if (lock64() != 0) { return -5; }
	result = writable_status64();
	if (result == 0) { result = read_inode64(((struct EXT2_NODE64 *) file->node)->ino, &inode); }
	if (result == 0) {
		result = write_data64(&inode, buffer, size, (uint64_t) offset);
		if (result > 0) { vfs_attr_written64(&inode.attr); }
		status = write_inode64(&inode, 0);
		if (status != 0 && result > 0) { result = status; }
	}
	(void) mutex64_unlock(&ext2_mutex64);
	return result;
}

static int64_t ext2_read64(struct UNIX_FILE64 *file, void *buffer, size_t size)
{
	int64_t result = read_file64(file, buffer, size, file->offset);

	if (result > 0) { file->offset += result; }
	return result;
}

static int64_t ext2_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size)
{
	int64_t result = write_file64(file, buffer, size, file->offset);

	if (result > 0) { file->offset += result; }
	return result;
}

static int64_t ext2_read_at64(struct UNIX_FILE64 *file, void *buffer, size_t size,
	int64_t offset)
{
	return read_file64(file, buffer, size, offset);
}

static int64_t ext2_write_at64(struct UNIX_FILE64 *file, const void *buffer, size_t size,
	int64_t offset)
{
	return write_file64(file, buffer, size, offset);
}

/* The cursor may pass EOF: reads there return 0, writes leave a hole. */
static int64_t ext2_seek64(struct UNIX_FILE64 *file, int64_t offset, int whence)
{
	int64_t base = whence == 1 ? file->offset : 0;

	if (whence == 2) {
		struct FILE_INFO64 info;
		int status = ext2_stat64(file->node, &info);

		if (status != 0) { return status; }
		base = info.size64;
	}
	if (offset > 0 && base > INT64_MAX - offset) { return -75; }
	if (base + offset < 0) { return -22; }
	file->offset = base + offset;
	return file->offset;
}

static int ext2_file_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info)
{
	return ext2_stat64(file->node, info);
}

static int ext2_truncate64(struct UNIX_FILE64 *file, int64_t size)
{
	struct EXT2_INODE64 inode;
	int status;

	if (size < 0) { return -22; }
	if ((uint64_t) size > EXT2_FILE_MAX64) { return -27; }
	if (lock64() != 0) { return -5; }
	status = writable_status64();
	if (status == 0) { status = read_inode64(((struct EXT2_NODE64 *) file->node)->ino, &inode); }
	if (status == 0) {
		vfs_attr_written64(&inode.attr);
		status = truncate_locked64(&inode, (uint64_t) size);
	}
	(void) mutex64_unlock(&ext2_mutex64);
	return status;
}

/* Every write is already on the device: flush its cache. A failed flush may
 * have lost any of them and nothing here can write them again, so it fails
 * the volume like a failed write; a retry must not report success. A
 * read-only mount has nothing to flush.
 */
static int ext2_sync64(struct UNIX_FILE64 *file)
{
	int status;

	(void) file;
	if (lock64() != 0) { return -5; }
	status = writable_status64();
	if (status == 0 && block64_flush() != 0) { status = fail64(); }
	(void) mutex64_unlock(&ext2_mutex64);
	return status == -30 ? 0 : status;
}

/* Validate the superblock at byte 1024 of `slice` and set the geometry. */
static int load_super64(const struct BLOCK64_SLICE *slice)
{
	const uint8_t *super = ext2_super64;
	uint32_t blocks, inodes, per_group, groups, first_ino;

	if (block64_slice_read(slice, 2, 2, ext2_super64) != 0) { return -5; }
	if (le16(super + 56) != 0xef53) { return -22; }
	if (le32(super + 76) != 1 || le32(super + 24) != 2 || le32(super + 28) != 2 ||
		le16(super + 88) != EXT2_INODE_SIZE64 || le32(super + 92) != 0 ||
		(le32(super + 96) & ~2U) != 0 || (le32(super + 100) & ~1U) != 0) { return -95; }
	blocks = le32(super + 4);
	inodes = le32(super + 0);
	per_group = le32(super + 40);
	first_ino = le32(super + 84);
	if (le32(super + 20) != 0 || le32(super + 32) != EXT2_GROUP_BLOCKS64 ||
		le32(super + 36) != EXT2_GROUP_BLOCKS64 || blocks < 2 ||
		(slice->count != 0 && blocks > slice->count / EXT2_SECTORS64) ||
		per_group == 0 || per_group > EXT2_GROUP_BLOCKS64 ||
		per_group % EXT2_INODES_PER_BLOCK64 != 0) { return -5; }
	groups = (blocks + EXT2_GROUP_BLOCKS64 - 1) / EXT2_GROUP_BLOCKS64;
	if ((uint64_t) groups * per_group != inodes || first_ino <= EXT2_ROOT_INO64 ||
		first_ino > inodes) { return -5; }
	ext2_slice64 = *slice;
	ext2_blocks64 = blocks;
	ext2_inodes64 = inodes;
	ext2_inodes_per_group64 = per_group;
	ext2_groups64 = groups;
	ext2_first_ino64 = first_ino;
	ext2_first_free64 = 1 + (groups + 127) / 128;
	return ext2_first_free64 < blocks ? 0 : -5;
}

int vfs_ext2_mount64(const char *path)
{
	static int mounted;
	struct BLOCK64_SLICE slice;
	struct EXT2_INODE64 inode;
	unsigned int index;
	int status;

	if (mounted) { return -16; }
	for (index = 0; index < BLOCK64_SLICES; index++) {
		if (block64_slice(index, &slice) == 0 && slice.type == EXT2_PARTITION_TYPE64) { break; }
	}
	if (index == BLOCK64_SLICES) { return -19; }
	if (mutex64_lock(&ext2_mutex64) != 0) { return -5; }
	/* A previous mount attempt may have read a different slice. */
	memset(metadata_tags64, 0, sizeof(metadata_tags64));
	metadata_next64 = 0;
	status = load_super64(&slice);
	if (status == 0) { status = read_inode64(EXT2_ROOT_INO64, &inode); }
	if (status == 0 && (inode.attr.mode & EXT2_TYPE_MASK64) != EXT2_DIRECTORY64) { status = -5; }
	(void) mutex64_unlock(&ext2_mutex64);
	if (status != 0) { return status; }
	status = vfs_mount_at64(&ext2_mount64, &ext2_root64.node, path);
	if (status != 0) { return status; }
	mounted = 1;
	/* Go read-write last, so a failed mount never touches the disk. A volume
	 * not cleanly unmounted stays read-only until host fsck.
	 */
	if (mutex64_lock(&ext2_mutex64) != 0) { return 0; }
	exec_blocks64 = (void *) memman64_alloc_4k(&memman64, EXT2_EXEC_SLOTS64 * EXT2_BLOCK64);
	if (le16(ext2_super64 + 58) == EXT2_STATE_CLEAN64) {
		put16(ext2_super64 + 58, 0);
		ext2_writable64 = write_super64() == 0 && block64_flush() == 0;
	}
	(void) mutex64_unlock(&ext2_mutex64);
	return 0;
}

int vfs_ext2_shutdown64(void)
{
	int status;

	if (mutex64_lock(&ext2_mutex64) != 0) { return -5; }
	/* A file still open loses its data now; the seal refuses its writes. */
	reap64(1);
	status = writable_status64();
	if (status == 0) {
		put16(ext2_super64 + 58, EXT2_STATE_CLEAN64);
		status = write_super64() == 0 ? block64_flush() : -5;
		if (status == 0) { ext2_writable64 = 0; }
		else { status = fail64(); }
	} else if (status == -30) {
		/* Only a read-only mount or a successful seal has nothing to
		 * flush. A failed write cannot be reconstructed on retry.
		 */
		status = 0;
	}
	(void) mutex64_unlock(&ext2_mutex64);
	return status;
}
