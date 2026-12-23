/* Device files mounted on /dev: null, tty and console, the set POSIX requires.
 * The directory is fixed; nothing here allocates, locks or sleeps.
 */
#include <fd64.h>
#include <kstring64.h>
#include <process_file64.h>
#include <vfs64.h>

struct DEVFS_FILE64 {
	struct VFS_NODE64 node;
	const char *name;
};

static int devfs_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out);
static int devfs_stat64(struct VFS_NODE64 *node, struct FILE_INFO64 *info);
static int devfs_open64(struct VFS_NODE64 *dir, const char *name, unsigned int flags,
	struct UNIX_FILE64 *file);
static const struct VFS_NODE_OPS64 devfs_ops64 = {
	.lookup = devfs_lookup64,
	.stat = devfs_stat64,
	.open = devfs_open64,
};

static int64_t null_read64(struct UNIX_FILE64 *file, void *buffer, size_t size);
static int64_t null_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size);
static int64_t null_seek64(struct UNIX_FILE64 *file, int64_t offset, int whence);
static int null_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info);
static int64_t null_read_at64(struct UNIX_FILE64 *file, void *buffer, size_t size,
	int64_t offset);
static int64_t null_write_at64(struct UNIX_FILE64 *file, const void *buffer,
	size_t size, int64_t offset);
static const struct PROCESS_FILE_OPS64 null_ops64 = {
	.read = null_read64,
	.write = null_write64,
	.seek = null_seek64,
	.stat = null_stat64,
	.read_at = null_read_at64,
	.write_at = null_write_at64,
};

static struct VFS_MOUNT64 devfs_mount64;
#define DEVFS_NODE64(kind, id) {1, (kind), (id), &devfs_mount64, &devfs_ops64}
/* Permanently owned here, so no count ever reaches zero. */
static struct VFS_NODE64 devfs_root64 = DEVFS_NODE64(VFS_NODE_DIR64, VFS_DEV_IDENTITY64);
static struct DEVFS_FILE64 devfs_files64[] = {
	{DEVFS_NODE64(VFS_NODE_FILE64, VFS_DEV_IDENTITY64 + 1), "null"},
	{DEVFS_NODE64(VFS_NODE_FILE64, VFS_TTY_IDENTITY64), "tty"},
	{DEVFS_NODE64(VFS_NODE_FILE64, VFS_TTY_IDENTITY64 + 1), "console"},
};

static int devfs_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out)
{
	(void) dir;
	for (size_t i = 0; i < sizeof(devfs_files64) / sizeof(devfs_files64[0]); i++) {
		if (strcmp(devfs_files64[i].name, name) != 0) { continue; }
		vfs_node_get64(&devfs_files64[i].node);
		*out = &devfs_files64[i].node;
		return 0;
	}
	return -2;
}

static int devfs_stat64(struct VFS_NODE64 *node, struct FILE_INFO64 *info)
{
	*info = (struct FILE_INFO64) {
		.identity64 = node->identity,
		.flags64 = node->type == VFS_NODE_DIR64 ? FILE_DIRECTORY64 : FILE_DEVICE64,
	};
	return 0;
}

/* CREATE and TRUNCATE leave a device alone, as `> /dev/null` needs; a new
 * name is EACCES.
 */
static int devfs_open64(struct VFS_NODE64 *dir, const char *name, unsigned int flags,
	struct UNIX_FILE64 *file)
{
	struct VFS_NODE64 *node;
	int status;

	if ((flags & ~15U) || ((flags & 3U) && !(flags & FILE_WRITING64)) ||
		((flags & FD64_OPEN_EXCL) && !(flags & FILE_CREATE64))) { return -22; }
	status = devfs_lookup64(dir, name, &node);
	if (status != 0) { return flags & FILE_CREATE64 ? -13 : status; }
	if (flags & FD64_OPEN_EXCL) {
		status = -17;
	} else if (node == &devfs_files64[0].node) {
		file->ops = &null_ops64;
	} else {
		/* NOTE: every process has one terminal, its console, so "console" is
		 * the same one; A3's sessions and TTYs tell them apart.
		 */
		status = process_file_console64(file);
	}
	if (status != 0) {
		vfs_node_put64(node);
		return status;
	}
	file->node = node;
	return 0;
}

int vfs_devfs_mount64(void)
{
	return vfs_mount_at64(&devfs_mount64, &devfs_root64, "/dev");
}

static int64_t null_read64(struct UNIX_FILE64 *file, void *buffer, size_t size)
{
	(void) file; (void) buffer; (void) size;
	return 0;
}

static int64_t null_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size)
{
	(void) file; (void) buffer;
	return (int64_t) size;
}

/* Always at 0, whatever was asked. */
static int64_t null_seek64(struct UNIX_FILE64 *file, int64_t offset, int whence)
{
	(void) file; (void) offset; (void) whence;
	return 0;
}

static int null_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info)
{
	return devfs_stat64(file->node, info);
}

static int64_t null_read_at64(struct UNIX_FILE64 *file, void *buffer, size_t size,
	int64_t offset)
{
	(void) offset;
	return null_read64(file, buffer, size);
}

static int64_t null_write_at64(struct UNIX_FILE64 *file, const void *buffer,
	size_t size, int64_t offset)
{
	(void) offset;
	return null_write64(file, buffer, size);
}
