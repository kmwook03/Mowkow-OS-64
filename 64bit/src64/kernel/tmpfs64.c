/* In-memory tmpfs mounted on /tmp: one flat directory of regular files. */
#include <fd64.h>
#include <kstring64.h>
#include <memory64.h>
#include <mutex64.h>
#include <process_file64.h>
#include <vfs64.h>

#define TMPFS_FILES64 64
/* Bit 63 keeps identities clear of FAT slots (cluster < 2^28, shifted by 32),
 * since STAT reports one device number for every mount.
 */
#define TMPFS_ROOT_IDENTITY64 (1ULL << 63)
/* FILE_INFO64 carries a 32-bit size. */
#define TMPFS_SIZE_MAX64 ((uint64_t) UINT32_MAX)

/* The name holds one
 * reference, lookups and OFDs the rest. `data` has `capacity` bytes and stays
 * zero past `size`, so growing over a hole reads back zeros.
 * An unlinked file has no name and goes with its last reference.
 */
struct TMPFS_FILE64 {
	struct VFS_NODE64 node;
	struct VFS_ATTR64 attr;
	int used;
	char name[VFS_NAME_MAX64 + 1];
	uint8_t *data;
	size_t size;
	size_t capacity;
};

static int tmpfs_readdir64(struct VFS_NODE64 *dir, uint64_t pos,
	struct UNIX_DIRENT64 *entry);
static int tmpfs_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out);
static int tmpfs_stat64(struct VFS_NODE64 *node, struct FILE_INFO64 *info);
static int tmpfs_open64(struct VFS_NODE64 *dir, const char *name, unsigned int flags,
	struct UNIX_FILE64 *file);
static int tmpfs_remove64(struct VFS_NODE64 *dir, const char *name, int directory);
static int tmpfs_attr64(struct VFS_NODE64 *node, struct VFS_ATTR64 *attr);
static int tmpfs_change_attr64(struct VFS_NODE64 *node, uint32_t mode, uint32_t uid,
	uint32_t gid);
static void tmpfs_release64(struct VFS_NODE64 *node);
static const struct VFS_NODE_OPS64 tmpfs_ops64 = {
	.readdir = tmpfs_readdir64,
	.lookup = tmpfs_lookup64,
	.stat = tmpfs_stat64,
	.open = tmpfs_open64,
	.remove = tmpfs_remove64,
	.attr = tmpfs_attr64,
	.change_attr = tmpfs_change_attr64,
	.release = tmpfs_release64,
};

static int64_t tmpfs_read64(struct UNIX_FILE64 *file, void *buffer, size_t size);
static int64_t tmpfs_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size);
static int64_t tmpfs_seek64(struct UNIX_FILE64 *file, int64_t offset, int whence);
static int tmpfs_file_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info);
static int tmpfs_truncate64(struct UNIX_FILE64 *file, int64_t size);
static int tmpfs_sync64(struct UNIX_FILE64 *file);
static int64_t tmpfs_read_at64(struct UNIX_FILE64 *file, void *buffer, size_t size,
	int64_t offset);
static int64_t tmpfs_write_at64(struct UNIX_FILE64 *file, const void *buffer,
	size_t size, int64_t offset);
static const struct PROCESS_FILE_OPS64 tmpfs_file_ops64 = {
	.read = tmpfs_read64,
	.write = tmpfs_write64,
	.seek = tmpfs_seek64,
	.stat = tmpfs_file_stat64,
	.truncate = tmpfs_truncate64,
	.sync = tmpfs_sync64,
	.read_at = tmpfs_read_at64,
	.write_at = tmpfs_write_at64,
};

/* Guards names, data, sizes and attributes; taken after an OFD mutex, never before. */
static struct MUTEX64 tmpfs_mutex64;
static struct VFS_MOUNT64 tmpfs_mount64;
static struct TMPFS_FILE64 tmpfs_files64[TMPFS_FILES64];
/* Permanently owned here, so its count never reaches zero. */
static struct VFS_NODE64 tmpfs_root64 = {
	.references = 1,
	.type = VFS_NODE_DIR64,
	.identity = TMPFS_ROOT_IDENTITY64,
	.mount = &tmpfs_mount64,
	.ops = &tmpfs_ops64,
};

/* Anybody makes files, and removes their own. */
static struct VFS_ATTR64 tmpfs_root_attr64 = {
	.mode = UNIX64_S_IFDIR | UNIX64_S_ISVTX | 0777, .links = 2,
};

/* Caller holds the mutex. */
static int tmpfs_readdir64(struct VFS_NODE64 *dir, uint64_t pos,
	struct UNIX_DIRENT64 *entry)
{
	int status = 0;

	(void) dir;
	if (mutex64_lock(&tmpfs_mutex64) != 0) { return -5; }
	for (; pos < TMPFS_FILES64; pos++) {
		struct TMPFS_FILE64 *file = &tmpfs_files64[pos];

		if (!file->used || file->name[0] == '\0') { continue; }
		entry->inode = file->node.identity;
		entry->type = file->attr.mode & UNIX64_S_IFMT;
		entry->next = (int64_t) pos + 1;
		status = str_copy64(entry->name, sizeof(entry->name), file->name) == 0 ? 1 : -5;
		break;
	}
	(void) mutex64_unlock(&tmpfs_mutex64);
	return status;
}

static struct VFS_ATTR64 *attr64(struct VFS_NODE64 *node)
{
	return node == &tmpfs_root64 ? &tmpfs_root_attr64 : &((struct TMPFS_FILE64 *) node)->attr;
}

/* Caller holds the mutex; the root is the only directory. */
static struct TMPFS_FILE64 *find64(const char *name)
{
	for (size_t i = 0; i < TMPFS_FILES64; i++) {
		struct TMPFS_FILE64 *file = &tmpfs_files64[i];

		if (file->used && strcmp(file->name, name) == 0) { return file; }
	}
	return NULL;
}

/* Caller holds the mutex. Shrinking zeroes the cut bytes and frees an empty
 * file's buffer; growth past capacity doubles it and is ENOSPC without memory.
 */
static int resize64(struct TMPFS_FILE64 *file, size_t size)
{
	if (size <= file->size) {
		if (size == 0 && file->data != NULL) {
			(void) memman64_free_4k(&memman64, (uintptr_t) file->data, file->capacity);
			file->data = NULL;
			file->capacity = 0;
		} else if (size < file->size) {
			memset(file->data + size, 0, file->size - size);
		}
		file->size = size;
		return 0;
	}
	if (size > file->capacity) {
		/* size <= TMPFS_SIZE_MAX64, so neither doubling nor rounding wraps. */
		size_t capacity = file->capacity * 2 > size ? file->capacity * 2 : size;
		uint8_t *data;

		capacity = (capacity + MEMMAN64_PAGE_SIZE - 1) & ~(MEMMAN64_PAGE_SIZE - 1);
		data = (uint8_t *) memman64_alloc_4k(&memman64, capacity);
		if (data == NULL) { return -28; }
		memset(data, 0, capacity);
		if (file->data != NULL) {
			memcpy(data, file->data, file->size);
			(void) memman64_free_4k(&memman64, (uintptr_t) file->data, file->capacity);
		}
		file->data = data;
		file->capacity = capacity;
	}
	file->size = size;
	return 0;
}

static int tmpfs_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out)
{
	struct TMPFS_FILE64 *file;

	(void) dir;
	if (mutex64_lock(&tmpfs_mutex64) != 0) { return -5; }
	file = find64(name);
	if (file != NULL) {
		vfs_node_get64(&file->node);
		*out = &file->node;
	}
	(void) mutex64_unlock(&tmpfs_mutex64);
	return file != NULL ? 0 : -2;
}

static int tmpfs_stat64(struct VFS_NODE64 *node, struct FILE_INFO64 *info)
{
	struct FILE_INFO64 result = {.identity64 = node->identity};

	if (node->type == VFS_NODE_DIR64) {
		result.flags64 = FILE_DIRECTORY64;
	} else {
		if (mutex64_lock(&tmpfs_mutex64) != 0) { return -5; }
		result.size64 = (uint32_t) ((struct TMPFS_FILE64 *) node)->size;
		(void) mutex64_unlock(&tmpfs_mutex64);
	}
	*info = result;
	return 0;
}

static int tmpfs_attr64(struct VFS_NODE64 *node, struct VFS_ATTR64 *attr)
{
	if (mutex64_lock(&tmpfs_mutex64) != 0) { return -5; }
	*attr = *attr64(node);
	(void) mutex64_unlock(&tmpfs_mutex64);
	return 0;
}

static int tmpfs_change_attr64(struct VFS_NODE64 *node, uint32_t mode, uint32_t uid,
	uint32_t gid)
{
	int status;

	if (mutex64_lock(&tmpfs_mutex64) != 0) { return -5; }
	status = vfs_attr_change64(attr64(node), mode, uid, gid);
	(void) mutex64_unlock(&tmpfs_mutex64);
	return status;
}

static int tmpfs_remove64(struct VFS_NODE64 *dir, const char *name, int directory)
{
	struct TMPFS_FILE64 *file;
	int status;

	(void) dir;
	if (mutex64_lock(&tmpfs_mutex64) != 0) { return -5; }
	file = find64(name);
	status = file == NULL ? -2 : vfs_may_remove64(&tmpfs_root_attr64, &file->attr);
	if (status == 0 && directory) { status = -20; }
	if (status == 0) {
		file->name[0] = '\0';
		file->attr.links = 0;
		vfs_attr_written64(&tmpfs_root_attr64);
	}
	(void) mutex64_unlock(&tmpfs_mutex64);
	if (status == 0) { vfs_node_put64(&file->node); }
	return status;
}

/* Nobody else can reach the file; the slot is free only at the end. */
static void tmpfs_release64(struct VFS_NODE64 *node)
{
	struct TMPFS_FILE64 *file = (struct TMPFS_FILE64 *) node;

	if (file->data != NULL) {
		(void) memman64_free_4k(&memman64, (uintptr_t) file->data, file->capacity);
	}
	file->data = NULL;
	file->size = file->capacity = 0;
	file->used = 0;
}

static int tmpfs_open64(struct VFS_NODE64 *dir, const char *name, unsigned int flags,
	struct UNIX_FILE64 *ofd)
{
	struct TMPFS_FILE64 *file;
	uint32_t mode = flags >> 16;
	int status = 0;

	(void) dir;
	flags &= 0xffff;
	if ((flags & ~63U) || ((flags & 3U) && !(flags & FILE_WRITING64)) ||
		((flags & FD64_OPEN_EXCL) && !(flags & FILE_CREATE64))) { return -22; }
	if (mutex64_lock(&tmpfs_mutex64) != 0) { return -5; }
	file = find64(name);
	if (file != NULL && (flags & FD64_OPEN_EXCL)) {
		status = -17;
	} else if (file == NULL && !(flags & FILE_CREATE64)) {
		status = -2;
	} else if (file != NULL) {
		status = vfs_permit_open64(&file->attr, ofd, flags);
		if (status == 0 && (file->attr.mode & UNIX64_S_IFMT) == UNIX64_S_IFSOCK &&
			!(flags & FD64_OPEN_SOCKET64)) { status = -6; }
	} else if ((status = vfs_permit64(&tmpfs_root_attr64, VFS_WRITE64 | VFS_EXEC64)) == 0) {
		/* No inodes left is ENOSPC, as on a full disk. */
		status = -28;
		for (size_t i = 0; i < TMPFS_FILES64 && file == NULL; i++) {
			if (tmpfs_files64[i].used) { continue; }
			file = &tmpfs_files64[i];
			file->used = 1;
			file->node = (struct VFS_NODE64) {
				1, VFS_NODE_FILE64, TMPFS_ROOT_IDENTITY64 + 1 + i,
				&tmpfs_mount64, &tmpfs_ops64,
			};
			memcpy(file->name, name, strlen(name) + 1);
			vfs_attr_new64(&file->attr, &tmpfs_root_attr64, mode |
				(flags & FD64_OPEN_SOCKET64 ? UNIX64_S_IFSOCK : UNIX64_S_IFREG));
			vfs_attr_written64(&tmpfs_root_attr64);
			status = 0;
		}
	}
	if (status == 0 && (flags & FILE_TRUNCATE64)) {
		(void) resize64(file, 0);
		vfs_attr_written64(&file->attr);
	}
	if (status == 0) {
		vfs_node_get64(&file->node);
		ofd->node = &file->node;
		ofd->ops = &tmpfs_file_ops64;
		ofd->offset = 0;
	}
	(void) mutex64_unlock(&tmpfs_mutex64);
	return status;
}

/* *offset is the OFD cursor (held under the OFD mutex) or a positional copy;
 * it advances by the bytes moved. A write never goes past TMPFS_SIZE_MAX64.
 */
static int64_t transfer64(struct UNIX_FILE64 *ofd, void *read_buffer,
	const void *write_buffer, size_t size, int64_t *offset)
{
	struct TMPFS_FILE64 *file = (struct TMPFS_FILE64 *) ofd->node;
	uint64_t start = (uint64_t) *offset;
	int64_t result = 0;

	if (size == 0) { return 0; }
	if (mutex64_lock(&tmpfs_mutex64) != 0) { return -5; }
	if (write_buffer != NULL) {
		if (start > TMPFS_SIZE_MAX64 || size > TMPFS_SIZE_MAX64 - start) {
			result = -27;
		} else if (start + size > file->size) {
			result = resize64(file, start + size);
		}
		if (result == 0) {
			memcpy(file->data + start, write_buffer, size);
			vfs_attr_written64(&file->attr);
			result = (int64_t) size;
		}
	} else if (start < file->size) {
		result = (int64_t) (size < file->size - start ? size : file->size - start);
		memcpy(read_buffer, file->data + start, (size_t) result);
	}
	(void) mutex64_unlock(&tmpfs_mutex64);
	if (result > 0) { *offset += result; }
	return result;
}

static int64_t tmpfs_read64(struct UNIX_FILE64 *file, void *buffer, size_t size)
{
	return transfer64(file, buffer, NULL, size, &file->offset);
}

static int64_t tmpfs_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size)
{
	return transfer64(file, NULL, buffer, size, &file->offset);
}

static int64_t tmpfs_read_at64(struct UNIX_FILE64 *file, void *buffer, size_t size,
	int64_t offset)
{
	return transfer64(file, buffer, NULL, size, &offset);
}

static int64_t tmpfs_write_at64(struct UNIX_FILE64 *file, const void *buffer,
	size_t size, int64_t offset)
{
	return transfer64(file, NULL, buffer, size, &offset);
}

/* Holes are allowed: the cursor may pass EOF and a write there zero-fills. */
static int64_t tmpfs_seek64(struct UNIX_FILE64 *file, int64_t offset, int whence)
{
	int64_t base = whence == 1 ? file->offset : 0;

	if (whence == 2) {
		if (mutex64_lock(&tmpfs_mutex64) != 0) { return -5; }
		base = (int64_t) ((struct TMPFS_FILE64 *) file->node)->size;
		(void) mutex64_unlock(&tmpfs_mutex64);
	}
	if (offset > 0 && base > INT64_MAX - offset) { return -75; }
	if (base + offset < 0) { return -22; }
	file->offset = base + offset;
	return file->offset;
}

static int tmpfs_file_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info)
{
	return tmpfs_stat64(file->node, info);
}

static int tmpfs_truncate64(struct UNIX_FILE64 *file, int64_t size)
{
	int status;

	if (size < 0) { return -22; }
	if ((uint64_t) size > TMPFS_SIZE_MAX64) { return -27; }
	if (mutex64_lock(&tmpfs_mutex64) != 0) { return -5; }
	status = resize64((struct TMPFS_FILE64 *) file->node, (size_t) size);
	if (status == 0) { vfs_attr_written64(attr64(file->node)); }
	(void) mutex64_unlock(&tmpfs_mutex64);
	return status;
}

/* Memory is the backing store: nothing to write back. */
static int tmpfs_sync64(struct UNIX_FILE64 *file)
{
	(void) file;
	return 0;
}

int vfs_tmpfs_mount64(void)
{
	return vfs_mount_at64(&tmpfs_mount64, &tmpfs_root64, "/tmp");
}
