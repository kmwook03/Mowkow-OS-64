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
static const struct VFS_NODE_OPS64 fat_ops64 = {
	.lookup = fat_lookup64,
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

int vfs_fat_mount_root64(void)
{
	return vfs_mount64(&fat_mount64, &fat_root64.node, NULL);
}
