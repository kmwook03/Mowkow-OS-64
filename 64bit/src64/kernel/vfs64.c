/* VFS nodes, mount table and component-by-component path walk. */
#include <arch/platform64.h>
#include <kstring64.h>
#include <vfs64.h>

/* Filled at boot and never shrunk (no unmount), so walks read it unlocked. */
static struct VFS_MOUNT64 *vfs_mounts64[VFS_MOUNTS64];

void vfs_node_get64(struct VFS_NODE64 *node)
{
	uint64_t irq = platform_irq_save64();

	node->references++;
	platform_irq_restore64(irq);
}

void vfs_node_put64(struct VFS_NODE64 *node)
{
	uint64_t irq = platform_irq_save64();
	unsigned int left = --node->references;

	platform_irq_restore64(irq);
	if (left == 0 && node->ops->release != NULL) { node->ops->release(node); }
}

int vfs_node_same64(const struct VFS_NODE64 *a, const struct VFS_NODE64 *b)
{
	return a->mount == b->mount && a->identity == b->identity;
}

static struct VFS_MOUNT64 *covering64(const struct VFS_NODE64 *node)
{
	for (size_t i = 0; i < VFS_MOUNTS64 && vfs_mounts64[i] != NULL; i++) {
		struct VFS_NODE64 *covered = vfs_mounts64[i]->covered;

		if (covered != NULL && vfs_node_same64(covered, node)) { return vfs_mounts64[i]; }
	}
	return NULL;
}

int vfs_mount64(struct VFS_MOUNT64 *mount, struct VFS_NODE64 *root,
	struct VFS_NODE64 *covered)
{
	size_t slot;

	if (mount == NULL || root == NULL || root->mount != mount) { return -22; }
	if (root->type != VFS_NODE_DIR64 ||
		(covered != NULL && covered->type != VFS_NODE_DIR64)) { return -20; }
	for (slot = 0; slot < VFS_MOUNTS64 && vfs_mounts64[slot] != NULL; slot++) {
		if (vfs_mounts64[slot] == mount) { return -16; }
	}
	if (covered == NULL) {
		if (slot != 0) { return -16; }
	} else {
		size_t parent;

		for (parent = 0; parent < slot && vfs_mounts64[parent] != covered->mount; parent++) { }
		if (parent == slot) { return -22; }
		/* No stacking: a mount root or an already covered directory is busy. */
		if (vfs_node_same64(covered, covered->mount->root) ||
			covering64(covered) != NULL) { return -16; }
	}
	if (slot == VFS_MOUNTS64) { return -12; }
	vfs_node_get64(root);
	if (covered != NULL) { vfs_node_get64(covered); }
	mount->root = root;
	mount->covered = covered;
	vfs_mounts64[slot] = mount;
	return 0;
}

struct VFS_NODE64 *vfs_root64(void)
{
	struct VFS_NODE64 *root = vfs_mounts64[0] != NULL ? vfs_mounts64[0]->root : NULL;

	if (root != NULL) { vfs_node_get64(root); }
	return root;
}

/* Replace *node with the root of every mount stacked on it. */
static void enter_mounts64(struct VFS_NODE64 **node)
{
	struct VFS_MOUNT64 *mount;

	while ((mount = covering64(*node)) != NULL) {
		vfs_node_get64(mount->root);
		vfs_node_put64(*node);
		*node = mount->root;
	}
}

/* "..": stay at the caller's root or "/", climb out of mount roots, then ask
 * the backend. Borrows node; returns a new reference.
 */
static int parent64(struct VFS_NODE64 *root, struct VFS_NODE64 *node,
	struct VFS_NODE64 **out)
{
	for (;;) {
		if (vfs_node_same64(node, root) ||
			(vfs_node_same64(node, node->mount->root) && node->mount->covered == NULL)) {
			vfs_node_get64(node);
			*out = node;
			return 0;
		}
		if (!vfs_node_same64(node, node->mount->root)) {
			return node->ops->lookup(node, "..", out);
		}
		node = node->mount->covered;
	}
}

int vfs_walk64(struct VFS_NODE64 *root, struct VFS_NODE64 *cwd, const char *text,
	struct VFS_NODE64 **out)
{
	struct VFS_PATH64 path;
	struct VFS_NODE64 *node;
	struct VFS_NODE64 *next;
	char name[VFS_NAME_MAX64 + 1];
	const char *part;
	size_t length;
	int final;
	int status;

	if (root == NULL || cwd == NULL || out == NULL) { return -22; }
	status = vfs_path_begin64(&path, text);
	if (status != 0) { return status; }
	node = path.absolute ? root : cwd;
	vfs_node_get64(node);
	while (vfs_path_next64(&path, &part, &length, &final) == 1) {
		if (node->type != VFS_NODE_DIR64) { status = -20; break; }
		if (length == 1 && part[0] == '.') { continue; }
		if (length == 2 && part[0] == '.' && part[1] == '.') {
			status = parent64(root, node, &next);
		} else {
			memcpy(name, part, length);
			name[length] = '\0';
			status = node->ops->lookup(node, name, &next);
			if (status == 0) { enter_mounts64(&next); }
		}
		if (status != 0) { break; }
		vfs_node_put64(node);
		node = next;
	}
	if (status == 0 && path.directory && node->type != VFS_NODE_DIR64) { status = -20; }
	if (status != 0) {
		vfs_node_put64(node);
		return status;
	}
	*out = node;
	return 0;
}
