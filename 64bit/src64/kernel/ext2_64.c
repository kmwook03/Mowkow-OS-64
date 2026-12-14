/* Read-only ext2 on the first MBR slice of type 0x83, mounted on /mnt.
 *
 * Accepted format (docs/unix/storage.md): revision 1, 4096-byte blocks and
 * fragments, 128-byte inodes, first data block 0, 32768 blocks per group,
 * no compat features, incompat FILETYPE at most, ro_compat SPARSE_SUPER at
 * most. Anything else is ENOTSUP; a bad magic is EINVAL; geometry, pointers
 * or records that do not fit are EIO. Every pointer is range-checked before
 * use and every walk is bounded by the inode's size.
 */
#include <arch/platform64.h>
#include <block64.h>
#include <fd64.h>
#include <kstring64.h>
#include <mutex64.h>
#include <process_file64.h>
#include <vfs64.h>

#define EXT2_BLOCK64 4096U
#define EXT2_SECTORS64 (EXT2_BLOCK64 / BLOCK64_SECTOR_SIZE)
#define EXT2_POINTERS64 (EXT2_BLOCK64 / 4U)
#define EXT2_INODE_SIZE64 128U
#define EXT2_ROOT_INO64 2U
#define EXT2_NODES64 64
/* 12 direct, single and double indirect cover far more; storage.md caps it. */
#define EXT2_FILE_MAX64 (1ULL << 30)
/* Bit 62 keeps identities clear of FAT slots and tmpfs (bit 63). */
#define EXT2_IDENTITY64 (1ULL << 62)
#define EXT2_PARTITION_TYPE64 0x83U

struct EXT2_INODE64 {
	uint16_t mode;
	uint64_t size;
	uint32_t block[15];
};

struct EXT2_NODE64 {
	struct VFS_NODE64 node;
	uint32_t ino;
};

static int ext2_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out);
static int ext2_stat64(struct VFS_NODE64 *node, struct FILE_INFO64 *info);
static int ext2_open64(struct VFS_NODE64 *dir, const char *name, unsigned int flags,
	struct UNIX_FILE64 *file);
static const struct VFS_NODE_OPS64 ext2_ops64 = {
	.lookup = ext2_lookup64,
	.stat = ext2_stat64,
	.open = ext2_open64,
};

static int64_t ext2_read64(struct UNIX_FILE64 *file, void *buffer, size_t size);
static int64_t ext2_seek64(struct UNIX_FILE64 *file, int64_t offset, int whence);
static int ext2_file_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info);
static int ext2_sync64(struct UNIX_FILE64 *file);
static int64_t ext2_read_at64(struct UNIX_FILE64 *file, void *buffer, size_t size,
	int64_t offset);
/* Read-only: no write, truncate or write_at, so OFD access checks refuse them. */
static const struct PROCESS_FILE_OPS64 ext2_file_ops64 = {
	.read = ext2_read64,
	.seek = ext2_seek64,
	.stat = ext2_file_stat64,
	.sync = ext2_sync64,
	.read_at = ext2_read_at64,
};

/* Geometry is fixed once mounted. The mutex guards the two block buffers.
 * NOTE: no cache; every access reads the slice. The writable step shares
 * the sector cache once it keys device LBAs.
 */
static struct MUTEX64 ext2_mutex64;
static struct BLOCK64_SLICE ext2_slice64;
static uint32_t ext2_blocks64, ext2_inodes64, ext2_inodes_per_group64;
/* Blocks below this hold the superblock and group descriptors. */
static uint32_t ext2_first_free64;
static uint8_t ext2_block_buffer64[EXT2_BLOCK64];
static uint8_t ext2_indirect64[EXT2_BLOCK64];

static struct VFS_MOUNT64 ext2_mount64;
static struct EXT2_NODE64 ext2_nodes64[EXT2_NODES64];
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

/* Callers range-check `block` first (pointer_valid64, inode table bounds). */
static int read_block64(uint32_t block, uint8_t *buffer)
{
	return block64_slice_read(&ext2_slice64, (uint64_t) block * EXT2_SECTORS64,
		EXT2_SECTORS64, buffer) != 0 ? -5 : 0;
}

/* Caller holds the mutex; uses ext2_block_buffer64. */
static int read_inode64(uint32_t ino, struct EXT2_INODE64 *inode)
{
	uint32_t group, index, table;
	const uint8_t *raw;
	int status;

	if (ino == 0 || ino > ext2_inodes64) { return -5; }
	group = (ino - 1) / ext2_inodes_per_group64;
	index = (ino - 1) % ext2_inodes_per_group64;
	/* Descriptors follow the superblock block; 128 of 32 bytes per block. */
	status = read_block64(1 + group / 128, ext2_block_buffer64);
	if (status != 0) { return status; }
	table = le32(ext2_block_buffer64 + (group % 128) * 32 + 8);
	if (table < ext2_first_free64 || table > ext2_blocks64 ||
		(ext2_inodes_per_group64 / (EXT2_BLOCK64 / EXT2_INODE_SIZE64)) >
			ext2_blocks64 - table) { return -5; }
	status = read_block64(table + index / (EXT2_BLOCK64 / EXT2_INODE_SIZE64),
		ext2_block_buffer64);
	if (status != 0) { return status; }
	raw = ext2_block_buffer64 + (index % (EXT2_BLOCK64 / EXT2_INODE_SIZE64)) *
		EXT2_INODE_SIZE64;
	inode->mode = le16(raw);
	inode->size = le32(raw + 4);
	for (int i = 0; i < 15; i++) { inode->block[i] = le32(raw + 40 + i * 4); }
	switch (inode->mode & 0xf000) {
	case 0x8000:
		inode->size |= (uint64_t) le32(raw + 108) << 32;
		if (inode->size > EXT2_FILE_MAX64) { return -95; }
		break;
	case 0x4000:
		if (inode->size % EXT2_BLOCK64 != 0 || inode->size > EXT2_FILE_MAX64) { return -5; }
		break;
	default:
		/* Symlinks and special files wait for VFS support. */
		return -95;
	}
	/* Triple indirection is beyond EXT2_FILE_MAX64: never a silent hole. */
	return inode->block[14] != 0 ? -95 : 0;
}

/* File data and indirect blocks never overlap the superblock or descriptors. */
static int pointer_valid64(uint32_t block)
{
	return block == 0 || (block >= ext2_first_free64 && block < ext2_blocks64);
}

/* Block number holding file block `index`, or 0 for a hole. Caller holds the
 * mutex; uses ext2_indirect64.
 */
static int map_block64(const struct EXT2_INODE64 *inode, uint32_t index, uint32_t *block)
{
	uint32_t pointer;
	int status;

	if (index < 12) {
		*block = inode->block[index];
		return pointer_valid64(*block) ? 0 : -5;
	}
	index -= 12;
	pointer = inode->block[index < EXT2_POINTERS64 ? 12 : 13];
	if (index >= EXT2_POINTERS64) {
		index -= EXT2_POINTERS64;
		if (pointer != 0) {
			status = pointer_valid64(pointer) ? read_block64(pointer, ext2_indirect64) : -5;
			if (status != 0) { return status; }
			pointer = le32(ext2_indirect64 + index / EXT2_POINTERS64 * 4);
		}
		index %= EXT2_POINTERS64;
	}
	if (pointer != 0) {
		status = pointer_valid64(pointer) ? read_block64(pointer, ext2_indirect64) : -5;
		if (status != 0) { return status; }
		pointer = le32(ext2_indirect64 + index * 4);
	}
	*block = pointer;
	return pointer_valid64(pointer) ? 0 : -5;
}

/* Copy file bytes [offset, offset + size) clipped to EOF; holes read zeros.
 * Caller holds the mutex.
 */
static int64_t read_data64(const struct EXT2_INODE64 *inode, uint8_t *out, size_t size,
	uint64_t offset)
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

		if (status == 0 && block != 0) { status = read_block64(block, ext2_block_buffer64); }
		if (status != 0) { return status; }
		if (block == 0) { memset(out + done, 0, chunk); }
		else { memcpy(out + done, ext2_block_buffer64 + within, chunk); }
		done += chunk;
	}
	return (int64_t) done;
}

/* Find `name` in directory inode `dir`: inode number or 0. Caller holds the
 * mutex.
 */
static int find_entry64(uint32_t dir, const char *name, uint32_t *ino)
{
	struct EXT2_INODE64 inode;
	size_t length = strlen(name);
	int status = read_inode64(dir, &inode);

	if (status != 0) { return status; }
	*ino = 0;
	for (uint32_t index = 0; index < inode.size / EXT2_BLOCK64; index++) {
		uint32_t block;

		status = map_block64(&inode, index, &block);
		/* A directory has no holes. */
		if (status == 0) { status = block == 0 ? -5 : read_block64(block, ext2_block_buffer64); }
		if (status != 0) { return status; }
		for (uint32_t offset = 0; offset < EXT2_BLOCK64;) {
			const uint8_t *record = ext2_block_buffer64 + offset;
			uint32_t entry = le32(record);
			uint16_t span = le16(record + 4);
			uint8_t used = record[6];

			/* used + 8 <= span also keeps every step at least 8 bytes. */
			if (span % 4 != 0 || span > EXT2_BLOCK64 - offset ||
				used + 8U > span || entry > ext2_inodes64) { return -5; }
			if (entry != 0 && used == length && memcmp(record + 8, name, length) == 0) {
				*ino = entry;
				return 0;
			}
			offset += span;
		}
	}
	return 0;
}

static struct EXT2_NODE64 *node_for64(uint32_t ino, const struct EXT2_INODE64 *inode)
{
	struct EXT2_NODE64 *found = NULL;
	uint64_t irq = platform_irq_save64();

	for (size_t i = 0; i < EXT2_NODES64 && found == NULL; i++) {
		if (ext2_nodes64[i].node.references == 0) { found = &ext2_nodes64[i]; }
	}
	if (found != NULL) { found->node.references = 1; }
	platform_irq_restore64(irq);
	if (found == NULL) { return NULL; }
	found->node.type = (inode->mode & 0xf000) == 0x4000 ? VFS_NODE_DIR64 : VFS_NODE_FILE64;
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
	uint32_t ino;
	int status = find_entry64(((struct EXT2_NODE64 *) dir)->ino, name, &ino);

	if (status == 0 && ino == 0) { status = -2; }
	if (status == 0) { status = read_inode64(ino, &inode); }
	if (status == 0 && (*out = node_for64(ino, &inode)) == NULL) { status = -23; }
	return status;
}

static int ext2_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out)
{
	struct EXT2_NODE64 *node;
	int status;

	if (mutex64_lock(&ext2_mutex64) != 0) { return -5; }
	status = lookup_locked64(dir, name, &node);
	(void) mutex64_unlock(&ext2_mutex64);
	if (status == 0) { *out = &node->node; }
	return status;
}

static int ext2_stat64(struct VFS_NODE64 *node, struct FILE_INFO64 *info)
{
	struct EXT2_INODE64 inode;
	int status;

	if (mutex64_lock(&ext2_mutex64) != 0) { return -5; }
	status = read_inode64(((struct EXT2_NODE64 *) node)->ino, &inode);
	(void) mutex64_unlock(&ext2_mutex64);
	if (status != 0) { return status; }
	/* NOTE: FILE_INFO64 is FAT-shaped: no ext2 times, owners or modes yet. */
	*info = (struct FILE_INFO64) {
		.identity64 = node->identity,
		.size64 = (uint32_t) inode.size,
		.flags64 = FILE_READONLY64 | FILE_VOLUME_READONLY64 |
			(node->type == VFS_NODE_DIR64 ? FILE_DIRECTORY64 : 0),
	};
	return 0;
}

static int ext2_open64(struct VFS_NODE64 *dir, const char *name, unsigned int flags,
	struct UNIX_FILE64 *file)
{
	struct EXT2_NODE64 *node;
	int status;

	if ((flags & ~15U) || ((flags & 3U) && !(flags & FILE_WRITING64)) ||
		((flags & FD64_OPEN_EXCL) && !(flags & FILE_CREATE64))) { return -22; }
	if (mutex64_lock(&ext2_mutex64) != 0) { return -5; }
	status = lookup_locked64(dir, name, &node);
	(void) mutex64_unlock(&ext2_mutex64);
	if (status == -2 && (flags & FILE_CREATE64)) { return -30; }
	if (status != 0) { return status; }
	status = flags & FD64_OPEN_EXCL ? -17 : node->node.type == VFS_NODE_DIR64 ? -21 :
		flags & FILE_WRITING64 ? -30 : 0;
	if (status != 0) {
		vfs_node_put64(&node->node);
		return status;
	}
	file->node = &node->node;
	file->ops = &ext2_file_ops64;
	file->offset = 0;
	return 0;
}

static int64_t read_file64(struct UNIX_FILE64 *file, void *buffer, size_t size,
	int64_t offset)
{
	struct EXT2_INODE64 inode;
	int64_t result;

	if (mutex64_lock(&ext2_mutex64) != 0) { return -5; }
	result = read_inode64(((struct EXT2_NODE64 *) file->node)->ino, &inode);
	if (result == 0) { result = read_data64(&inode, buffer, size, (uint64_t) offset); }
	(void) mutex64_unlock(&ext2_mutex64);
	return result;
}

static int64_t ext2_read64(struct UNIX_FILE64 *file, void *buffer, size_t size)
{
	int64_t result = read_file64(file, buffer, size, file->offset);

	if (result > 0) { file->offset += result; }
	return result;
}

static int64_t ext2_read_at64(struct UNIX_FILE64 *file, void *buffer, size_t size,
	int64_t offset)
{
	return read_file64(file, buffer, size, offset);
}

/* The cursor may pass EOF, where reads return 0. */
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

/* Nothing is ever dirty on a read-only mount. */
static int ext2_sync64(struct UNIX_FILE64 *file)
{
	(void) file;
	return 0;
}

/* Validate the superblock at byte 1024 of `slice` and set the geometry. */
static int load_super64(const struct BLOCK64_SLICE *slice)
{
	const uint8_t *super = ext2_block_buffer64;
	uint32_t blocks, inodes, per_group, groups;

	if (block64_slice_read(slice, 2, 2, ext2_block_buffer64) != 0) { return -5; }
	if (le16(super + 56) != 0xef53) { return -22; }
	if (le32(super + 76) != 1 || le32(super + 24) != 2 || le32(super + 28) != 2 ||
		le16(super + 88) != EXT2_INODE_SIZE64 || le32(super + 92) != 0 ||
		(le32(super + 96) & ~2U) != 0 || (le32(super + 100) & ~1U) != 0) { return -95; }
	blocks = le32(super + 4);
	inodes = le32(super + 0);
	per_group = le32(super + 40);
	if (le32(super + 20) != 0 || le32(super + 32) != 8 * EXT2_BLOCK64 ||
		le32(super + 36) != 8 * EXT2_BLOCK64 || blocks < 2 ||
		(slice->count != 0 && blocks > slice->count / EXT2_SECTORS64) ||
		per_group == 0 || per_group > 8 * EXT2_BLOCK64 ||
		per_group % (EXT2_BLOCK64 / EXT2_INODE_SIZE64) != 0) { return -5; }
	groups = (blocks + 8 * EXT2_BLOCK64 - 1) / (8 * EXT2_BLOCK64);
	if ((uint64_t) groups * per_group != inodes || inodes < EXT2_ROOT_INO64) { return -5; }
	ext2_slice64 = *slice;
	ext2_blocks64 = blocks;
	ext2_inodes64 = inodes;
	ext2_inodes_per_group64 = per_group;
	ext2_first_free64 = 1 + (groups + 127) / 128;
	return ext2_first_free64 < blocks ? 0 : -5;
}

int vfs_ext2_mount64(void)
{
	struct BLOCK64_SLICE slice;
	struct EXT2_INODE64 inode;
	struct VFS_NODE64 *root, *covered;
	unsigned int index;
	int status;

	for (index = 0; index < BLOCK64_SLICES; index++) {
		if (block64_slice(index, &slice) == 0 && slice.type == EXT2_PARTITION_TYPE64) { break; }
	}
	if (index == BLOCK64_SLICES) { return -19; }
	if (mutex64_lock(&ext2_mutex64) != 0) { return -5; }
	status = load_super64(&slice);
	if (status == 0) { status = read_inode64(EXT2_ROOT_INO64, &inode); }
	if (status == 0 && (inode.mode & 0xf000) != 0x4000) { status = -5; }
	(void) mutex64_unlock(&ext2_mutex64);
	if (status != 0) { return status; }
	root = vfs_root64();
	if (root == NULL) { return -5; }
	status = vfs_walk64(root, root, "/mnt", &covered);
	vfs_node_put64(root);
	if (status != 0) { return status; }
	status = vfs_mount64(&ext2_mount64, &ext2_root64.node, covered);
	vfs_node_put64(covered);
	return status;
}
