/* VFS nodes, mount table and component-by-component path walk. */
#include <arch/platform64.h>
#include <credentials64.h>
#include <fd64.h>
#include <kstring64.h>
#include <process_file64.h>
#include <unix_wait64.h>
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

int vfs_mount_at64(struct VFS_MOUNT64 *mount, struct VFS_NODE64 *root, const char *path)
{
	struct VFS_NODE64 *top, *covered;
	int status;

	if (strcmp(path, "/") == 0) { return vfs_mount64(mount, root, NULL); }
	top = vfs_root64();
	if (top == NULL) { return -5; }
	status = vfs_walk64(top, top, path, &covered);
	vfs_node_put64(top);
	if (status != 0) { return status; }
	status = vfs_mount64(mount, root, covered);
	vfs_node_put64(covered);
	return status;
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

int vfs_permit64(const struct VFS_ATTR64 *attr, unsigned int want)
{
	uint32_t uid = credentials64_current()->uid[UNIX64_ID_EFFECTIVE];
	uint32_t allowed = attr->mode;

	if (uid == 0) {
		return (want & VFS_EXEC64) && !(attr->mode & 0111) &&
			(attr->mode & UNIX64_S_IFMT) != UNIX64_S_IFDIR ? -13 : 0;
	}
	/* The first class that fits decides, even if a later one allows more. */
	if (uid == attr->uid) {
		allowed >>= 6;
	} else if (credentials64_in_group(attr->gid)) {
		allowed >>= 3;
	}
	return want & ~allowed ? -13 : 0;
}

int vfs_permit_open64(const struct VFS_ATTR64 *attr, const struct UNIX_FILE64 *file,
	unsigned int flags)
{
	return vfs_permit64(attr, flags & FD64_OPEN_EXEC64 ? VFS_EXEC64 :
		(file->flags & PROCESS_FILE_READ64 ? VFS_READ64 : 0) |
		(file->flags & PROCESS_FILE_WRITE64 ? VFS_WRITE64 : 0));
}

int vfs_may_remove64(const struct VFS_ATTR64 *dir, const struct VFS_ATTR64 *attr)
{
	uint32_t uid = credentials64_current()->uid[UNIX64_ID_EFFECTIVE];
	int status = vfs_permit64(dir, VFS_WRITE64 | VFS_EXEC64);

	return status == 0 && (dir->mode & 01000) && uid != 0 && uid != dir->uid &&
		uid != attr->uid ? -1 : status;
}

void vfs_attr_new64(struct VFS_ATTR64 *attr, const struct VFS_ATTR64 *dir, uint32_t mode)
{
	const struct UNIX_CREDENTIALS64 *self = credentials64_current();
	int64_t now = unix_seconds64();
	int inherit = !!(dir->mode & UNIX64_S_ISGID);

	*attr = (struct VFS_ATTR64) {
		.mode = mode | (inherit && (mode & UNIX64_S_IFMT) == UNIX64_S_IFDIR ?
			UNIX64_S_ISGID : 0),
		.uid = self->uid[UNIX64_ID_EFFECTIVE],
		.gid = inherit ? dir->gid : self->gid[UNIX64_ID_EFFECTIVE],
		.links = 1, .accessed = now, .modified = now, .changed = now,
	};
}

void vfs_attr_written64(struct VFS_ATTR64 *attr)
{
	attr->modified = attr->changed = unix_seconds64();
	if (credentials64_current()->uid[UNIX64_ID_EFFECTIVE] != 0) {
		attr->mode &= ~(uint32_t) (UNIX64_S_ISUID | UNIX64_S_ISGID);
	}
}

int vfs_attr_change64(struct VFS_ATTR64 *attr, uint32_t mode, uint32_t uid, uint32_t gid)
{
	uint32_t self = credentials64_current()->uid[UNIX64_ID_EFFECTIVE];
	int directory = (attr->mode & UNIX64_S_IFMT) == UNIX64_S_IFDIR;

	if (self != 0 && (self != attr->uid || (uid != VFS_KEEP64 && uid != self) ||
		(gid != VFS_KEEP64 && gid != attr->gid && !credentials64_in_group(gid)))) { return -1; }
	if (mode != VFS_KEEP64) {
		/* An owner outside the file's group may not lend that group out. */
		if (self != 0 && !directory && !credentials64_in_group(attr->gid)) {
			mode &= ~(uint32_t) UNIX64_S_ISGID;
		}
		attr->mode = (attr->mode & UNIX64_S_IFMT) | (mode & 07777);
	} else if (!directory) {
		attr->mode &= ~(uint32_t) (UNIX64_S_ISUID | UNIX64_S_ISGID);
	}
	if (uid != VFS_KEEP64) { attr->uid = uid; }
	if (gid != VFS_KEEP64) { attr->gid = gid; }
	attr->changed = unix_seconds64();
	return 0;
}

int vfs_attr64(struct VFS_NODE64 *node, struct VFS_ATTR64 *attr)
{
	*attr = (struct VFS_ATTR64) {
		.mode = 0755 | (node->type == VFS_NODE_DIR64 ? UNIX64_S_IFDIR : UNIX64_S_IFREG),
		.links = 1,
	};
	return node->ops->attr != NULL ? node->ops->attr(node, attr) : 0;
}

/* Root may search anything: spare it the backend's read. */
static int search64(struct VFS_NODE64 *dir)
{
	struct VFS_ATTR64 attr;
	int status;

	if (credentials64_current()->uid[UNIX64_ID_EFFECTIVE] == 0) { return 0; }
	status = vfs_attr64(dir, &attr);
	return status != 0 ? status : vfs_permit64(&attr, VFS_EXEC64);
}

/* `last` selects vfs_walk_parent64(): stop before the final plain name. */
static int walk64(struct VFS_NODE64 *root, struct VFS_NODE64 *cwd, const char *text,
	struct VFS_NODE64 **out, char *last)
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
	/* A path with no components ("/") has no last name. */
	status = last != NULL ? -21 : 0;
	while (vfs_path_next64(&path, &part, &length, &final) == 1) {
		int dot = length == 1 && part[0] == '.';
		int dotdot = length == 2 && part[0] == '.' && part[1] == '.';

		if (node->type != VFS_NODE_DIR64) { status = -20; break; }
		if ((status = search64(node)) != 0) { break; }
		if (last != NULL && final) {
			status = dot || dotdot || path.directory ? -21 : 0;
			if (status == 0) {
				memcpy(last, part, length);
				last[length] = '\0';
			}
			break;
		}
		if (dot) { continue; }
		if (dotdot) {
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

int vfs_walk64(struct VFS_NODE64 *root, struct VFS_NODE64 *cwd, const char *text,
	struct VFS_NODE64 **out)
{
	return walk64(root, cwd, text, out, NULL);
}

int vfs_walk_parent64(struct VFS_NODE64 *root, struct VFS_NODE64 *cwd, const char *text,
	struct VFS_NODE64 **parent, char *name)
{
	if (name == NULL) { return -22; }
	return walk64(root, cwd, text, parent, name);
}

static int walk_path64(struct VFS_NODE64 *cwd, const char *text, struct VFS_NODE64 **node)
{
	struct VFS_NODE64 *root = vfs_root64();
	int status;

	if (root == NULL) { return -5; }
	status = vfs_walk64(root, cwd != NULL ? cwd : root, text, node);
	vfs_node_put64(root);
	return status;
}

int vfs_stat_path64(struct VFS_NODE64 *cwd, const char *text, struct FILE_INFO64 *info,
	struct VFS_ATTR64 *attr)
{
	struct VFS_NODE64 *node;
	int status = walk_path64(cwd, text, &node);

	if (status != 0) { return status; }
	status = node->ops->stat(node, info);
	if (status == 0 && attr != NULL) {
		attr->mode = 0;
		if (node->ops->attr != NULL) { status = node->ops->attr(node, attr); }
	}
	vfs_node_put64(node);
	return status;
}

int vfs_change_attr64(struct VFS_NODE64 *node, uint32_t mode, uint32_t uid, uint32_t gid)
{
	return node->ops->change_attr != NULL ? node->ops->change_attr(node, mode, uid, gid) : -95;
}

int vfs_change_attr_path64(struct VFS_NODE64 *cwd, const char *text, uint32_t mode,
	uint32_t uid, uint32_t gid)
{
	struct VFS_NODE64 *node;
	int status = walk_path64(cwd, text, &node);

	if (status != 0) { return status; }
	status = vfs_change_attr64(node, mode, uid, gid);
	vfs_node_put64(node);
	return status;
}

int vfs_chdir64(struct VFS_NODE64 **cwd, char *cwd_path, const char *text)
{
	struct VFS_NODE64 *root = vfs_root64();
	struct VFS_NODE64 *node, *start;
	char canonical[VFS_PATH_MAX64], before[VFS_PATH_MAX64];
	uint64_t irq;
	int status;

	if (root == NULL) { return -5; }
	/* Another thread may change it meanwhile; the later one wins whole. */
	irq = platform_irq_save64();
	start = *cwd != NULL ? *cwd : root;
	vfs_node_get64(start);
	memcpy(before, cwd_path, sizeof(before));
	platform_irq_restore64(irq);
	status = vfs_walk64(root, start, text, &node);
	vfs_node_put64(start);
	vfs_node_put64(root);
	if (status != 0) { return status; }
	status = node->type != VFS_NODE_DIR64 ? -20 : search64(node);
	if (status == 0) { status = vfs_path_join64(canonical, before, text); }
	if (status == 0) {
		irq = platform_irq_save64();
		start = *cwd;
		*cwd = node;
		memcpy(cwd_path, canonical, strlen(canonical) + 1);
		platform_irq_restore64(irq);
		node = start;
	}
	if (node != NULL) { vfs_node_put64(node); }
	return status;
}

static int directory_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info)
{
	return file->node->ops->stat(file->node, info);
}

static int64_t directory_seek64(struct UNIX_FILE64 *file, int64_t offset, int whence)
{
	if (whence == 1 && offset == 0) { return file->offset; }
	if (whence != 0 || offset < 0) { return -22; }
	file->offset = offset;
	return offset;
}

/* Positions 0 and 1 are "." and "..", including across mount roots. */
static int directory_next64(struct UNIX_FILE64 *file, struct UNIX_DIRENT64 *entry)
{
	struct VFS_NODE64 *dir = file->node;
	struct VFS_NODE64 *parent;
	struct VFS_PATH64 path;
	int status;

	if (file->offset < 2) {
		entry->type = UNIX64_S_IFDIR;
		entry->next = file->offset + 1;
		if (file->offset == 0) {
			entry->inode = dir->identity;
			memcpy(entry->name, ".", 2);
		} else {
			status = parent64(vfs_mounts64[0]->root, dir, &parent);
			if (status != 0) { return status; }
			entry->inode = parent->identity;
			vfs_node_put64(parent);
			memcpy(entry->name, "..", 3);
		}
		return 1;
	}
	status = dir->ops->readdir(dir, (uint64_t) file->offset - 2, entry);
	if (status <= 0) { return status; }
	if (entry->next > INT64_MAX - 2 || entry->next <= file->offset - 2 ||
		strchr(entry->name, '/') != NULL) { return -5; }
	status = vfs_path_begin64(&path, entry->name);
	if (status != 0) { return status; }
	entry->next += 2;
	return 1;
}

static const struct PROCESS_FILE_OPS64 directory_ops64 = {
	.stat = directory_stat64,
	.seek = directory_seek64,
	.readdir = directory_next64,
};

static int open_directory64(struct VFS_NODE64 *cwd, struct UNIX_FILE64 *file, const char *text)
{
	struct VFS_NODE64 *dir;
	struct VFS_ATTR64 attr;
	int status = walk_path64(cwd, text, &dir);

	if (status != 0) { return status; }
	if (dir->type != VFS_NODE_DIR64) { status = -20; }
	else if (dir->ops->readdir == NULL) { status = -95; }
	else if ((status = vfs_attr64(dir, &attr)) == 0) {
		status = vfs_permit64(&attr, VFS_READ64);
	}
	if (status != 0) {
		vfs_node_put64(dir);
		return status;
	}
	file->node = dir;
	file->ops = &directory_ops64;
	return 0;
}

int vfs_open_path64(struct VFS_NODE64 *cwd, struct UNIX_FILE64 *file, const char *text,
	unsigned int flags)
{
	struct VFS_NODE64 *root;
	struct VFS_NODE64 *node;
	char name[VFS_NAME_MAX64 + 1];
	int status;

	if (flags & FD64_OPEN_DIRECTORY64) { return open_directory64(cwd, file, text); }
	root = vfs_root64();
	if (root == NULL) { return -5; }
	if (cwd == NULL) { cwd = root; }
	status = vfs_walk_parent64(root, cwd, text, &node, name);
	if (status == 0) {
		status = node->ops->open != NULL ? node->ops->open(node, name, flags, file) : -95;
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

/* EBUSY when a mount covers the directory `name` in `dir`. A covered name
 * cannot move or vanish, so the answer holds until the backend runs. A
 * missing name is left for the backend to report.
 */
static int uncovered64(struct VFS_NODE64 *dir, const char *name)
{
	struct VFS_NODE64 *node;
	size_t i;
	int status;

	for (i = 0; i < VFS_MOUNTS64 && vfs_mounts64[i] != NULL; i++) {
		if (vfs_mounts64[i]->covered != NULL &&
			vfs_mounts64[i]->covered->mount == dir->mount) { break; }
	}
	if (i == VFS_MOUNTS64 || vfs_mounts64[i] == NULL) { return 0; }
	status = dir->ops->lookup(dir, name, &node);
	if (status != 0) { return status == -2 ? 0 : status; }
	status = covering64(node) != NULL ? -16 : 0;
	vfs_node_put64(node);
	return status;
}

/* For LINK, `dir` is the file; RENAME and LINK need `to`. */
static int change64(unsigned int op, struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 *to, const char *target)
{
	const struct VFS_NODE_OPS64 *ops = dir->ops;

	switch (op & 0xffff) {
	case VFS_UNLINK64:
	case VFS_RMDIR64:
		return ops->remove != NULL ? ops->remove(dir, name, op == VFS_RMDIR64) : -95;
	case VFS_MKDIR64:
		return ops->mkdir != NULL ? ops->mkdir(dir, name, op >> 16) : -95;
	case VFS_RENAME64:
		return ops->rename != NULL ? ops->rename(dir, name, to, target) : -95;
	case VFS_LINK64:
		return ops->link != NULL ? ops->link(dir, to, target) : -95;
	default:
		return -22;
	}
}

/* walk_parent64() for a name to change; `plain` replaces its EISDIR. */
static int change_parent64(struct VFS_NODE64 *root, struct VFS_NODE64 *cwd, const char *text,
	struct VFS_NODE64 **parent, char *name, int plain)
{
	int status = vfs_walk_parent64(root, cwd, text, parent, name);

	return status == -21 ? plain : status;
}

int vfs_change_path64(struct VFS_NODE64 *cwd, unsigned int op, const char *text,
	const char *target)
{
	struct VFS_NODE64 *root = vfs_root64();
	struct VFS_NODE64 *dir = NULL;
	struct VFS_NODE64 *to = NULL;
	char name[VFS_NAME_MAX64 + 1];
	char last[VFS_NAME_MAX64 + 1];
	int status;

	if (root == NULL) { return -5; }
	if (cwd == NULL) { cwd = root; }
	if (op == VFS_LINK64) {
		status = vfs_walk64(root, cwd, text, &dir);
	} else {
		status = change_parent64(root, cwd, text, &dir, name,
			op == VFS_UNLINK64 ? -21 : (op & 0xffff) == VFS_MKDIR64 ? -17 : -22);
	}
	if (status == 0 && (op == VFS_RENAME64 || op == VFS_LINK64)) {
		status = change_parent64(root, cwd, target, &to, last,
			op == VFS_LINK64 ? -17 : -22);
		if (status == 0 && to->mount != dir->mount) { status = -18; }
	}
	if (status == 0 && (op == VFS_RMDIR64 || op == VFS_RENAME64)) {
		status = uncovered64(dir, name);
	}
	if (status == 0 && op == VFS_RENAME64) { status = uncovered64(to, last); }
	if (status == 0) { status = change64(op, dir, name, to, last); }
	if (to != NULL) { vfs_node_put64(to); }
	if (dir != NULL) { vfs_node_put64(dir); }
	vfs_node_put64(root);
	return status;
}
