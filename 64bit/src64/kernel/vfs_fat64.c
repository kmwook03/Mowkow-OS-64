/* FAT32 root directory as a VFS mount. FAT has no subdirectory walk yet. */
#include <arch/platform64.h>
#include <credentials64.h>
#include <fd64.h>
#include <kstring64.h>
#include <process_file64.h>
#include <vfs64.h>

#define FAT_NODES64 64
/* Matches STAT: entries are (cluster >= 2) << 32 | offset, never 1. */
#define FAT_ROOT_IDENTITY64 1U

/* `handle` is the entry snapshot a lookup found; it reloads before any I/O. */
struct FAT_NODE64 {
	struct VFS_NODE64 node;
	struct FDHANDLE64 handle;
};

static int fat_readdir64(struct VFS_NODE64 *dir, uint64_t pos,
	struct UNIX_DIRENT64 *entry);
static int fat_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out);
static int fat_stat64(struct VFS_NODE64 *node, struct FILE_INFO64 *info);
static int fat_open64(struct VFS_NODE64 *dir, const char *name, unsigned int flags,
	struct UNIX_FILE64 *file);
static const struct VFS_NODE_OPS64 fat_ops64 = {
	.readdir = fat_readdir64,
	.lookup = fat_lookup64,
	.stat = fat_stat64,
	.open = fat_open64,
};

static struct VFS_MOUNT64 fat_mount64;
/* A zero count marks a free slot (no release callback needed); allocation
 * and put are irq-save.
 */
static struct FAT_NODE64 fat_nodes64[FAT_NODES64];
/* Permanently owned here, so its count never reaches zero. */
static struct FAT_NODE64 fat_root64 = {
	.node = {
		.references = 1,
		.type = VFS_NODE_DIR64,
		.identity = FAT_ROOT_IDENTITY64,
		.mount = &fat_mount64,
		.ops = &fat_ops64,
	},
};

static int fat_readdir64(struct VFS_NODE64 *dir, uint64_t pos,
	struct UNIX_DIRENT64 *entry)
{
	struct FDPOS64 at;
	struct FDINFO64 info;
	uint32_t next;
	int status;

	if (dir->identity != FAT_ROOT_IDENTITY64) { return -95; }
	if (pos > UINT32_MAX) { return 0; }
	status = fd64_readdir_checked((uint32_t) pos, &info, &at, entry->name, &next);
	if (status <= 0) { return status; }
	entry->inode = ((uint64_t) at.cluster << 32) | at.offset;
	entry->type = info.type & 0x10 ? UNIX64_S_IFDIR : UNIX64_S_IFREG;
	entry->next = next;
	return 1;
}

static int fat_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out)
{
	struct FDHANDLE64 handle;
	struct FAT_NODE64 *found = NULL;
	uint64_t irq;
	int status;

	/* Nodes exist only for root entries, so ".." of one is the root. */
	if (strcmp(name, "..") == 0) {
		vfs_node_get64(&fat_root64.node);
		*out = &fat_root64.node;
		return 0;
	}
	if (dir->identity != FAT_ROOT_IDENTITY64) { return -95; }
	if (strlen(name) >= FD64_NAME_MAX) { return -36; }
	status = fd64_lookup_entry_checked(&handle, name);
	if (status != 0) { return status; }
	irq = platform_irq_save64();
	for (size_t i = 0; i < FAT_NODES64 && found == NULL; i++) {
		if (fat_nodes64[i].node.references == 0) { found = &fat_nodes64[i]; }
	}
	if (found != NULL) { found->node.references = 1; }
	platform_irq_restore64(irq);
	if (found == NULL) { return -23; }
	found->handle = handle;
	found->node.type = handle.info.type & 0x10 ? VFS_NODE_DIR64 : VFS_NODE_FILE64;
	found->node.identity = ((uint64_t) handle.dir.cluster << 32) | handle.dir.offset;
	found->node.mount = &fat_mount64;
	found->node.ops = &fat_ops64;
	*out = &found->node;
	return 0;
}

static int fat_stat64(struct VFS_NODE64 *node, struct FILE_INFO64 *info)
{
	struct FDHANDLE64 handle;

	if (node->identity == FAT_ROOT_IDENTITY64) { return fd64_stat_checked(NULL, "/", info); }
	/* A copy: the checked stat rereads the entry and never moves a cursor. */
	handle = ((struct FAT_NODE64 *) node)->handle;
	return fd64_stat_checked(&handle, NULL, info);
}

int vfs_fat_mount64(const char *path)
{
	return vfs_mount_at64(&fat_mount64, &fat_root64.node, path);
}

/* The reserved OFD already carries the FAT ops; only the handle changes. The
 * files are root's 0755.
 */
static int fat_open64(struct VFS_NODE64 *dir, const char *name, unsigned int flags,
	struct UNIX_FILE64 *file)
{
	if (dir->identity != FAT_ROOT_IDENTITY64) { return -95; }
	if (strlen(name) >= FD64_NAME_MAX) { return -36; }
	flags &= 0xffff & ~FD64_OPEN_EXEC64;
	if ((flags & FILE_WRITING64) &&
		credentials64_current()->uid[UNIX64_ID_EFFECTIVE] != 0) {
		int status = fd64_lookup_entry_checked(&file->handle, name);

		return status == 0 || (flags & FILE_CREATE64) ? -13 : status;
	}
	return fd64_open_checked(&file->handle, name, flags);
}
