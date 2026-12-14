/* FAT32 root directory as a VFS mount. FAT has no subdirectory walk yet. */
#include <arch/platform64.h>
#include <fd64.h>
#include <kstring64.h>
#include <vfs64.h>

#define FAT_NODES64 64
/* Matches STAT: entries are (cluster >= 2) << 32 | offset, never 1. */
#define FAT_ROOT_IDENTITY64 1U

/* `handle` is the entry snapshot a lookup found; it reloads before any I/O. */
struct FAT_NODE64 {
	struct VFS_NODE64 node;
	struct FDHANDLE64 handle;
};

static int fat_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out);
static int fat_stat64(struct VFS_NODE64 *node, struct FILE_INFO64 *info);
static const struct VFS_NODE_OPS64 fat_ops64 = {
	.lookup = fat_lookup64,
	.stat = fat_stat64,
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

static int fat_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out)
{
	struct FDHANDLE64 handle;
	struct FAT_NODE64 *found = NULL;
	uint64_t irq;
	int status;

	/* Covers ".." of a FAT subdirectory entry too. */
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

int vfs_fat_mount_root64(void)
{
	return vfs_mount64(&fat_mount64, &fat_root64.node, NULL);
}

int vfs_fat_open_path64(struct VFS_NODE64 *cwd, struct FDHANDLE64 *fh, const char *text,
	unsigned int flags)
{
	struct VFS_NODE64 *root = vfs_root64();
	struct VFS_NODE64 *node;
	char name[VFS_NAME_MAX64 + 1];
	int status;

	if (root == NULL) { return -5; }
	if (cwd == NULL) { cwd = root; }
	status = vfs_walk_parent64(root, cwd, text, &node, name);
	if (status == 0) {
		status = node->ops == &fat_ops64 && node->identity == FAT_ROOT_IDENTITY64 ?
			(strlen(name) < FD64_NAME_MAX ? fd64_open_checked(fh, name, flags) : -36) : -95;
		vfs_node_put64(node);
	} else if (status == -21) {
		/* No plain last name: whatever exists there is a directory. */
		status = vfs_walk64(root, cwd, text, &node);
		if (status == 0) {
			vfs_node_put64(node);
			status = flags & FD64_OPEN_EXCL ? -17 : -21;
		} else if (status == -2 && (flags & FILE_CREATE64)) {
			status = -21;
		}
	}
	vfs_node_put64(root);
	return status;
}
