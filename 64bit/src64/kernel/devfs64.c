/* Device files mounted on /dev: null, tty and console, the set POSIX requires, and
 * pseudoterminals: ptmx, which makes one, and pts/N. All nodes are fixed.
 */
#include <arch/platform64.h>
#include <fd64.h>
#include <kstring64.h>
#include <process_file64.h>
#include <pty64.h>
#include <vfs64.h>

struct DEVFS_FILE64 {
	struct VFS_NODE64 node;
	const char *name;
};

static int devfs_readdir64(struct VFS_NODE64 *dir, uint64_t pos,
	struct UNIX_DIRENT64 *entry);
static int devfs_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out);
static int devfs_stat64(struct VFS_NODE64 *node, struct FILE_INFO64 *info);
static int devfs_open64(struct VFS_NODE64 *dir, const char *name, unsigned int flags,
	struct UNIX_FILE64 *file);
static int devfs_attr64(struct VFS_NODE64 *node, struct VFS_ATTR64 *attr);
static int devfs_change_attr64(struct VFS_NODE64 *node, uint32_t mode, uint32_t uid,
	uint32_t gid);
static const struct VFS_NODE_OPS64 devfs_ops64 = {
	.readdir = devfs_readdir64,
	.lookup = devfs_lookup64,
	.stat = devfs_stat64,
	.open = devfs_open64,
	.attr = devfs_attr64,
	.change_attr = devfs_change_attr64,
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
	{DEVFS_NODE64(VFS_NODE_FILE64, VFS_TTY_IDENTITY64 + 2), "ptmx"},
	{DEVFS_NODE64(VFS_NODE_DIR64, VFS_TTY_IDENTITY64 + 3), "pts"},
};
#define DEVFS_PTMX64 (&devfs_files64[3].node)
#define DEVFS_PTS64 (&devfs_files64[4].node)
#define DEVFS_PTS_IDENTITY64 (VFS_TTY_IDENTITY64 + 16)
/* A name exists only while its terminal does. */
static struct VFS_NODE64 devfs_pts64[TTY64_MAX];

static int devfs_readdir64(struct VFS_NODE64 *dir, uint64_t pos,
	struct UNIX_DIRENT64 *entry)
{
	struct VFS_NODE64 *node;

	if (dir == DEVFS_PTS64) {
		_Static_assert(TTY64_MAX <= 100, "two decimal digits for a terminal number");
		for (; pos < TTY64_MAX; pos++) {
			struct TTY64 *tty = tty64_pseudo((uint32_t) pos);

			if (tty == NULL) { continue; }
			tty64_put(tty);
			break;
		}
		if (pos >= TTY64_MAX) { return 0; }
		if (pos >= 10) { entry->name[0] = (char) ('0' + pos / 10); }
		entry->name[pos >= 10] = (char) ('0' + pos % 10);
		node = &devfs_pts64[pos];
	} else {
		if (pos >= sizeof(devfs_files64) / sizeof(devfs_files64[0])) { return 0; }
		node = &devfs_files64[pos].node;
		if (str_copy64(entry->name, sizeof(entry->name), devfs_files64[pos].name)) { return -5; }
	}
	entry->inode = node->identity;
	entry->type = node->type == VFS_NODE_DIR64 ? UNIX64_S_IFDIR : UNIX64_S_IFCHR;
	entry->next = (int64_t) pos + 1;
	return 1;
}

/* Only the decimal form that names one terminal. */
static int devfs_lookup_pts64(const char *name, struct VFS_NODE64 **out)
{
	uint32_t number = 0;
	struct TTY64 *tty;

	if (strcmp(name, "..") == 0) {
		*out = &devfs_root64;
	} else {
		if (*name == '\0' || (name[0] == '0' && name[1] != '\0')) { return -2; }
		for (; *name != '\0'; name++) {
			if (*name < '0' || *name > '9' || number >= TTY64_MAX) { return -2; }
			number = number * 10 + (uint32_t) (*name - '0');
		}
		tty = tty64_pseudo(number);
		if (tty == NULL) { return -2; }
		tty64_put(tty);
		*out = &devfs_pts64[number];
	}
	vfs_node_get64(*out);
	return 0;
}

static int devfs_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out)
{
	if (dir == DEVFS_PTS64) { return devfs_lookup_pts64(name, out); }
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

/* Only terminals in /dev/pts have an owner, since they come and go. */
static int devfs_attr64(struct VFS_NODE64 *node, struct VFS_ATTR64 *attr)
{
	struct TTY64 *tty = node->identity < DEVFS_PTS_IDENTITY64 ? NULL :
		tty64_pseudo((uint32_t) (node->identity - DEVFS_PTS_IDENTITY64));

	*attr = (struct VFS_ATTR64) {
		.mode = node->type == VFS_NODE_DIR64 ? UNIX64_S_IFDIR | 0755 : UNIX64_S_IFCHR | 0666,
		.links = 1,
	};
	if (tty != NULL) {
		uint64_t irq = platform_irq_save64();

		*attr = tty->attr;
		platform_irq_restore64(irq);
		tty64_put(tty);
	}
	return 0;
}

static int devfs_change_attr64(struct VFS_NODE64 *node, uint32_t mode, uint32_t uid,
	uint32_t gid)
{
	struct TTY64 *tty = node->identity < DEVFS_PTS_IDENTITY64 ? NULL :
		tty64_pseudo((uint32_t) (node->identity - DEVFS_PTS_IDENTITY64));
	uint64_t irq;
	int status;

	if (tty == NULL) { return -95; }
	irq = platform_irq_save64();
	status = vfs_attr_change64(&tty->attr, mode, uid, gid);
	platform_irq_restore64(irq);
	tty64_put(tty);
	return status;
}

/* CREATE and TRUNCATE leave a device alone, as `> /dev/null` needs; a new
 * name is EACCES.
 */
static int devfs_open64(struct VFS_NODE64 *dir, const char *name, unsigned int flags,
	struct UNIX_FILE64 *file)
{
	struct VFS_NODE64 *node;
	struct VFS_ATTR64 attr;
	int status;

	flags &= 0xffff;
	if ((flags & ~31U) || ((flags & 3U) && !(flags & FILE_WRITING64)) ||
		((flags & FD64_OPEN_EXCL) && !(flags & FILE_CREATE64))) { return -22; }
	status = devfs_lookup64(dir, name, &node);
	if (status != 0) { return flags & FILE_CREATE64 ? -13 : status; }
	if (flags & FD64_OPEN_EXCL) {
		status = -17;
	} else if (node->type == VFS_NODE_DIR64) {
		status = -21;
	} else if ((status = devfs_attr64(node, &attr)) != 0 ||
		(status = vfs_permit_open64(&attr, file, flags)) != 0) {
		/* Not for this user. */
	} else if (node == &devfs_files64[0].node) {
		file->ops = &null_ops64;
	} else if (node == DEVFS_PTMX64) {
		status = pty64_open_master(file);
	} else if (dir == DEVFS_PTS64) {
		status = pty64_open(file, (uint32_t) (node - devfs_pts64));
	} else {
		/* NOTE: "console" is the session's terminal too; no other exists that
		 * the whole system shares.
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
	for (uint32_t i = 0; i < TTY64_MAX; i++) {
		devfs_pts64[i] = (struct VFS_NODE64)
			DEVFS_NODE64(VFS_NODE_FILE64, DEVFS_PTS_IDENTITY64 + i);
	}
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
