#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <vfs64.h>

#include "vfs_user64.h"

#define CHECK64(condition) do { \
	if (!(condition)) { \
		fprintf(stderr, "VFS check failed at line %d\n", __LINE__); \
		return 1; \
	} \
} while (0)

static int irq_depth64;

uint64_t platform_irq_save64(void) { return (uint64_t) irq_depth64++; }
void platform_irq_restore64(uint64_t state)
{
	if ((uint64_t) --irq_depth64 != state) { irq_depth64 = -1000; }
}

/* Two fake trees; ids are per mount and each root is 1. B covers /mnt.
 * A: / {etc {passwd, deep {}}, mnt {}, file}   B: / {data, sub {}}
 * Looking up "eio" anywhere fails with EIO.
 */
struct FAKE_ENTRY64 {
	uint64_t id;
	uint64_t parent;
	const char *name;
	unsigned int type;
};

static const struct FAKE_ENTRY64 tree_a64[] = {
	{1, 1, "", VFS_NODE_DIR64}, {2, 1, "etc", VFS_NODE_DIR64},
	{3, 2, "passwd", VFS_NODE_FILE64}, {4, 1, "mnt", VFS_NODE_DIR64},
	{5, 1, "file", VFS_NODE_FILE64}, {6, 2, "deep", VFS_NODE_DIR64}, {0, 0, NULL, 0},
};
static const struct FAKE_ENTRY64 tree_b64[] = {
	{1, 1, "", VFS_NODE_DIR64}, {2, 1, "data", VFS_NODE_FILE64},
	{3, 1, "sub", VFS_NODE_DIR64}, {0, 0, NULL, 0},
};

struct FAKE_NODE64 {
	struct VFS_NODE64 node;
	int used;
};

static struct VFS_MOUNT64 mount_a64, mount_b64, mount_c64, mount_d64;
static struct FAKE_NODE64 pool64[32];
static int live64, contract64;
static struct VFS_NODE64 *root_a64, *root_b64;

static int fake_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out);
static void fake_release64(struct VFS_NODE64 *node);
static int fake_remove64(struct VFS_NODE64 *dir, const char *name, int directory);
static int fake_rename64(struct VFS_NODE64 *dir, const char *name, struct VFS_NODE64 *to,
	const char *target);
static const struct VFS_NODE_OPS64 fake_ops64 = {
	.lookup = fake_lookup64,
	.release = fake_release64,
	.remove = fake_remove64,
	.rename = fake_rename64,
};

static struct VFS_NODE64 *make64(struct VFS_MOUNT64 *mount, const struct FAKE_ENTRY64 *entry)
{
	for (size_t i = 0; i < sizeof(pool64) / sizeof(pool64[0]); i++) {
		if (pool64[i].used) { continue; }
		pool64[i].used = 1;
		pool64[i].node = (struct VFS_NODE64) {1, entry->type, entry->id, mount, &fake_ops64};
		live64++;
		return &pool64[i].node;
	}
	return NULL;
}

static int fake_lookup64(struct VFS_NODE64 *dir, const char *name,
	struct VFS_NODE64 **out)
{
	const struct FAKE_ENTRY64 *tree = dir->mount == &mount_a64 ? tree_a64 : tree_b64;
	int dotdot = strcmp(name, "..") == 0;

	/* The walker owns ".", mount-root ".." and the directory check. */
	if (strcmp(name, ".") == 0 || dir->type != VFS_NODE_DIR64 || strchr(name, '/') ||
		strlen(name) > VFS_NAME_MAX64 || (dotdot && dir->identity == 1)) { contract64 = 1; }
	if (strcmp(name, "eio") == 0) { return -5; }
	for (const struct FAKE_ENTRY64 *e = tree; e->name != NULL; e++) {
		if (dotdot ? e->id == tree[dir->identity - 1].parent :
			e->id != 1 && e->parent == dir->identity && strcmp(e->name, name) == 0) {
			*out = make64(dir->mount, e);
			return *out != NULL ? 0 : -23;
		}
	}
	return -2;
}

static void fake_release64(struct VFS_NODE64 *node)
{
	((struct FAKE_NODE64 *) node)->used = 0;
	live64--;
}

static int changes64;

static int fake_remove64(struct VFS_NODE64 *dir, const char *name, int directory)
{
	(void) dir; (void) name; (void) directory;
	changes64++;
	return 0;
}

static int fake_rename64(struct VFS_NODE64 *dir, const char *name, struct VFS_NODE64 *to,
	const char *target)
{
	(void) dir; (void) name; (void) to; (void) target;
	changes64++;
	return 0;
}

static int clean64(int before)
{
	CHECK64(live64 == before && irq_depth64 == 0 && contract64 == 0);
	return 0;
}

/* Resolve, compare with a hand-written (mount, id), release. */
static int walk_is64(struct VFS_NODE64 *root, struct VFS_NODE64 *cwd, const char *path,
	struct VFS_MOUNT64 *mount, uint64_t id)
{
	struct VFS_NODE64 *found = NULL;
	int before = live64;

	CHECK64(vfs_walk64(root, cwd, path, &found) == 0);
	CHECK64(found->mount == mount && found->identity == id);
	vfs_node_put64(found);
	return clean64(before);
}

static int walk_fails64(struct VFS_NODE64 *root, struct VFS_NODE64 *cwd, const char *path,
	int error)
{
	struct VFS_NODE64 *found = (struct VFS_NODE64 *) 0x1;
	int before = live64;

	CHECK64(vfs_walk64(root, cwd, path, &found) == error);
	CHECK64(found == (struct VFS_NODE64 *) 0x1);
	return clean64(before);
}

static struct VFS_NODE64 *at64(const char *path)
{
	struct VFS_NODE64 *found = NULL;

	return vfs_walk64(root_a64, root_a64, path, &found) == 0 ? found : NULL;
}

static int test_mount_rules64(void)
{
	struct VFS_NODE64 *mnt, *file, *again, *root_c;

	CHECK64(vfs_root64() == NULL);
	root_a64 = make64(&mount_a64, &tree_a64[0]);
	root_b64 = make64(&mount_b64, &tree_b64[0]);
	mnt = make64(&mount_a64, &tree_a64[3]);
	file = make64(&mount_a64, &tree_a64[4]);
	CHECK64(vfs_mount_at64(&mount_b64, root_b64, "/mnt") == -5);
	/* B cannot cover a directory of a tree that is not mounted yet. */
	CHECK64(vfs_mount64(&mount_b64, root_b64, mnt) == -22);
	CHECK64(vfs_mount64(&mount_a64, root_b64, NULL) == -22);
	CHECK64(vfs_mount64(NULL, root_a64, NULL) == -22);
	CHECK64(vfs_mount64(&mount_a64, file, NULL) == -20);
	CHECK64(vfs_mount64(&mount_a64, root_a64, NULL) == 0 && root_a64->references == 2);
	CHECK64(vfs_mount64(&mount_a64, root_a64, NULL) == -16);
	CHECK64(vfs_mount64(&mount_b64, root_b64, NULL) == -16);
	CHECK64(vfs_mount64(&mount_b64, root_b64, file) == -20);
	CHECK64(vfs_mount64(&mount_b64, root_b64, root_a64) == -16);
	CHECK64(vfs_mount_at64(&mount_b64, root_b64, "/missing") == -2);
	CHECK64(vfs_mount_at64(&mount_b64, root_b64, "/file") == -20);
	CHECK64(vfs_mount_at64(&mount_b64, root_b64, "/") == -16);
	CHECK64(vfs_mount64(&mount_b64, root_b64, mnt) == 0);
	CHECK64(mnt->references == 2 && root_b64->references == 2);
	/* Busy by identity: another node for /mnt is still covered. */
	again = make64(&mount_a64, &tree_a64[3]);
	root_c = make64(&mount_c64, &tree_b64[0]);
	CHECK64(vfs_mount64(&mount_c64, root_c, again) == -16);
	CHECK64(vfs_mount64(&mount_c64, root_c, root_b64) == -16);
	vfs_node_put64(again);
	vfs_node_put64(root_c);
	vfs_node_put64(file);
	vfs_node_put64(mnt);
	CHECK64(mnt->references == 1 && live64 == 3);
	struct VFS_NODE64 *root = vfs_root64();

	CHECK64(root == root_a64 && root_a64->references == 3);
	vfs_node_put64(root);
	vfs_node_put64(root_b64);
	return clean64(3);
}

static int test_walks64(void)
{
	struct VFS_NODE64 *etc, *deep, *sub, *mnt;

	CHECK64(walk_is64(root_a64, root_a64, "/", &mount_a64, 1) == 0);
	CHECK64(walk_is64(root_a64, root_a64, "//.//", &mount_a64, 1) == 0);
	CHECK64(walk_is64(root_a64, root_a64, "/etc/passwd", &mount_a64, 3) == 0);
	CHECK64(walk_is64(root_a64, root_a64, "etc/./deep/", &mount_a64, 6) == 0);
	CHECK64(walk_is64(root_a64, root_a64, "/etc/../file", &mount_a64, 5) == 0);
	CHECK64(walk_is64(root_a64, root_a64, "/../../etc/..", &mount_a64, 1) == 0);
	/* Mount crossing both ways. */
	CHECK64(walk_is64(root_a64, root_a64, "/mnt", &mount_b64, 1) == 0);
	CHECK64(walk_is64(root_a64, root_a64, "/mnt/data", &mount_b64, 2) == 0);
	CHECK64(walk_is64(root_a64, root_a64, "/mnt/sub/..", &mount_b64, 1) == 0);
	CHECK64(walk_is64(root_a64, root_a64, "/mnt/..", &mount_a64, 1) == 0);
	CHECK64(walk_is64(root_a64, root_a64, "/mnt/sub/../../etc", &mount_a64, 2) == 0);
	/* Relative paths start at cwd; absolute ones ignore it. */
	etc = at64("/etc");
	deep = at64("/etc/deep");
	sub = at64("/mnt/sub");
	mnt = at64("/mnt");
	CHECK64(etc && deep && sub && mnt && mnt->mount == &mount_b64);
	CHECK64(walk_is64(root_a64, etc, "passwd", &mount_a64, 3) == 0);
	CHECK64(walk_is64(root_a64, deep, ".", &mount_a64, 6) == 0);
	CHECK64(walk_is64(root_a64, deep, "../../file", &mount_a64, 5) == 0);
	CHECK64(walk_is64(root_a64, deep, "/mnt/data", &mount_b64, 2) == 0);
	CHECK64(walk_is64(root_a64, sub, "../../etc/passwd", &mount_a64, 3) == 0);
	/* A process root confines "..": inside A, and at a mount root. */
	CHECK64(walk_is64(etc, deep, "../../../..", &mount_a64, 2) == 0);
	CHECK64(walk_is64(etc, etc, "/passwd", &mount_a64, 3) == 0);
	CHECK64(walk_is64(mnt, sub, "../..", &mount_b64, 1) == 0);
	CHECK64(walk_is64(mnt, mnt, "/data", &mount_b64, 2) == 0);
	/* Non-directories: intermediate, ".", trailing slash, "..". */
	CHECK64(walk_fails64(root_a64, root_a64, "/file/", -20) == 0);
	CHECK64(walk_fails64(root_a64, root_a64, "/file/.", -20) == 0);
	CHECK64(walk_fails64(root_a64, root_a64, "/file/missing", -20) == 0);
	CHECK64(walk_fails64(root_a64, root_a64, "/etc/passwd/..", -20) == 0);
	CHECK64(walk_fails64(root_a64, sub, "../data/", -20) == 0);
	/* Backend and path errors release every intermediate reference. */
	CHECK64(walk_fails64(root_a64, root_a64, "/missing", -2) == 0);
	CHECK64(walk_fails64(root_a64, root_a64, "/etc/missing/x", -2) == 0);
	CHECK64(walk_fails64(root_a64, root_a64, "/mnt/sub/eio", -5) == 0);
	CHECK64(walk_fails64(root_a64, root_a64, "", -2) == 0);
	CHECK64(walk_fails64(root_a64, root_a64, "/etc/\xff", -84) == 0);
	CHECK64(walk_fails64(NULL, root_a64, "/", -22) == 0);
	CHECK64(walk_fails64(root_a64, NULL, "/", -22) == 0);
	CHECK64(vfs_walk64(root_a64, root_a64, "/", NULL) == -22);
	vfs_node_put64(etc);
	vfs_node_put64(deep);
	vfs_node_put64(sub);
	vfs_node_put64(mnt);
	return clean64(3);
}

static int parent_is64(struct VFS_NODE64 *cwd, const char *path, struct VFS_MOUNT64 *mount,
	uint64_t id, const char *expected)
{
	struct VFS_NODE64 *parent = NULL;
	char name[VFS_NAME_MAX64 + 1];
	int before = live64;

	memset(name, 'x', sizeof(name));
	CHECK64(vfs_walk_parent64(root_a64, cwd, path, &parent, name) == 0);
	CHECK64(parent->mount == mount && parent->identity == id);
	CHECK64(parent->type == VFS_NODE_DIR64 && strcmp(name, expected) == 0);
	vfs_node_put64(parent);
	return clean64(before);
}

static int parent_fails64(const char *path, int error)
{
	struct VFS_NODE64 *parent = (struct VFS_NODE64 *) 0x1;
	char name[VFS_NAME_MAX64 + 1] = "untouched";
	int before = live64;

	CHECK64(vfs_walk_parent64(root_a64, root_a64, path, &parent, name) == error);
	CHECK64(parent == (struct VFS_NODE64 *) 0x1 && strcmp(name, "untouched") == 0);
	return clean64(before);
}

/* The last plain name is returned unlooked-up; its parent is resolved. */
static int test_walk_parent64(void)
{
	struct VFS_NODE64 *etc = at64("/etc");
	char longest[VFS_NAME_MAX64 + 2] = "/";

	CHECK64(parent_is64(root_a64, "/new", &mount_a64, 1, "new") == 0);
	CHECK64(parent_is64(root_a64, "new", &mount_a64, 1, "new") == 0);
	CHECK64(parent_is64(root_a64, "//etc//passwd", &mount_a64, 2, "passwd") == 0);
	CHECK64(parent_is64(etc, "../etc/./x", &mount_a64, 2, "x") == 0);
	CHECK64(parent_is64(etc, "deep/eio", &mount_a64, 6, "eio") == 0);
	CHECK64(parent_is64(root_a64, "/mnt/data", &mount_b64, 1, "data") == 0);
	CHECK64(parent_is64(root_a64, "/mnt/sub/..//f", &mount_b64, 1, "f") == 0);
	/* "/mnt" names the covered directory in A; the open, not the walk,
	 * decides whether a mount hides it.
	 */
	CHECK64(parent_is64(root_a64, "/mnt", &mount_a64, 1, "mnt") == 0);
	memset(longest + 1, 'l', VFS_NAME_MAX64);
	longest[VFS_NAME_MAX64 + 1] = '\0';
	CHECK64(parent_is64(root_a64, longest, &mount_a64, 1, longest + 1) == 0);
	/* No plain last name, or a broken prefix. */
	CHECK64(parent_fails64("/", -21) == 0);
	CHECK64(parent_fails64(".", -21) == 0);
	CHECK64(parent_fails64("/etc/..", -21) == 0);
	CHECK64(parent_fails64("/etc/", -21) == 0);
	CHECK64(parent_fails64("/missing/..", -2) == 0);
	CHECK64(parent_fails64("/file/new", -20) == 0);
	CHECK64(parent_fails64("/file/", -21) == 0);
	CHECK64(parent_fails64("/missing/new", -2) == 0);
	CHECK64(parent_fails64("/eio/new", -5) == 0);
	CHECK64(parent_fails64("", -2) == 0);
	CHECK64(vfs_walk_parent64(root_a64, root_a64, "/x", &etc, NULL) == -22);
	vfs_node_put64(etc);
	return clean64(3);
}

static int cwd_is64(struct VFS_NODE64 *cwd, const char *path, struct VFS_MOUNT64 *mount,
	uint64_t id, const char *text)
{
	CHECK64(cwd != NULL && cwd->mount == mount && cwd->identity == id);
	CHECK64(strcmp(path, text) == 0);
	return 0;
}

/* chdir keeps a node and its canonical text in step; failure changes neither. */
static int test_chdir64(void)
{
	static char path[VFS_PATH_MAX64];
	struct VFS_NODE64 *cwd = NULL;
	int before = live64;

	path[0] = '\0';
	CHECK64(vfs_chdir64(&cwd, path, "etc") == 0);
	CHECK64(cwd_is64(cwd, path, &mount_a64, 2, "/etc") == 0 && live64 == before + 1);
	CHECK64(vfs_chdir64(&cwd, path, "deep/.") == 0);
	CHECK64(cwd_is64(cwd, path, &mount_a64, 6, "/etc/deep") == 0 && live64 == before + 1);
	CHECK64(vfs_chdir64(&cwd, path, "../../mnt/sub/") == 0);
	CHECK64(cwd_is64(cwd, path, &mount_b64, 3, "/mnt/sub") == 0);
	CHECK64(vfs_chdir64(&cwd, path, "..") == 0);
	CHECK64(cwd_is64(cwd, path, &mount_b64, 1, "/mnt") == 0);
	/* Relative stat and open helpers start at this node. */
	CHECK64(walk_is64(root_a64, cwd, "data", &mount_b64, 2) == 0);
	CHECK64(vfs_chdir64(&cwd, path, "/etc/passwd") == -20);
	CHECK64(vfs_chdir64(&cwd, path, "missing") == -2);
	CHECK64(vfs_chdir64(&cwd, path, "sub/eio") == -5);
	CHECK64(vfs_chdir64(&cwd, path, "") == -2);
	CHECK64(cwd_is64(cwd, path, &mount_b64, 1, "/mnt") == 0 && live64 == before + 1);
	/* Text that would overflow PATH_MAX is refused without a leak. */
	CHECK64(vfs_chdir64(&cwd, path, "/") == 0);
	CHECK64(cwd_is64(cwd, path, &mount_a64, 1, "") == 0);
	path[0] = '/';
	memset(path + 1, 'p', VFS_PATH_MAX64 - 8);
	path[VFS_PATH_MAX64 - 7] = '\0';
	CHECK64(vfs_chdir64(&cwd, path, "etc/deep") == -36);
	CHECK64(cwd->identity == 1 && strlen(path) == VFS_PATH_MAX64 - 7 && live64 == before);
	CHECK64(vfs_chdir64(&cwd, path, "etc") == 0 && strlen(path) == VFS_PATH_MAX64 - 3);
	vfs_node_put64(cwd);
	return clean64(before);
}

/* `calls` is whether the backend may see the change. */
static int change_is64(unsigned int op, const char *text, const char *target, int status,
	int calls)
{
	int before = live64;

	changes64 = 0;
	CHECK64(vfs_change_path64(NULL, op, text, target) == status && changes64 == calls);
	return clean64(before);
}

/* B covers /mnt in A; nothing is mounted inside B. */
static int test_covered_names64(void)
{
	CHECK64(change_is64(VFS_RMDIR64, "/mnt", NULL, -16, 0) == 0);
	CHECK64(change_is64(VFS_RMDIR64, "/etc/../mnt", NULL, -16, 0) == 0);
	CHECK64(change_is64(VFS_RENAME64, "/mnt", "/new", -16, 0) == 0);
	CHECK64(change_is64(VFS_RENAME64, "/etc/deep", "/mnt", -16, 0) == 0);
	CHECK64(change_is64(VFS_RENAME64, "/etc", "/mnt/sub", -18, 0) == 0);
	CHECK64(change_is64(VFS_RENAME64, "/file", "/eio", -5, 0) == 0);
	/* Other names, a missing one, and the mounted tree reach the backend. */
	CHECK64(change_is64(VFS_RMDIR64, "/etc", NULL, 0, 1) == 0);
	CHECK64(change_is64(VFS_RMDIR64, "/etc/mnt", NULL, 0, 1) == 0);
	CHECK64(change_is64(VFS_RENAME64, "/file", "/new", 0, 1) == 0);
	CHECK64(change_is64(VFS_RMDIR64, "/mnt/sub", NULL, 0, 1) == 0);
	CHECK64(change_is64(VFS_RENAME64, "/mnt/eio", "/mnt/sub", 0, 1) == 0);
	return 0;
}

/* Last, because a full table changes nothing else here. */
static int test_mount_table_full64(void)
{
	struct VFS_NODE64 *deep = at64("/etc/deep");
	struct VFS_NODE64 *root_c = make64(&mount_c64, &tree_b64[0]);
	struct VFS_NODE64 *root_d = make64(&mount_d64, &tree_b64[0]);
	struct VFS_NODE64 *spare[2];
	static struct VFS_MOUNT64 extra64[2];
	struct VFS_NODE64 *data;

	CHECK64(vfs_mount64(&mount_c64, root_c, deep) == 0);
	CHECK64(walk_is64(root_a64, root_a64, "/etc/deep/sub/..", &mount_c64, 1) == 0);
	data = at64("/etc/deep/sub");
	CHECK64(data != NULL && data->mount == &mount_c64);
	CHECK64(vfs_mount64(&mount_d64, root_d, data) == 0);
	spare[0] = at64("/mnt/sub");
	spare[1] = make64(&extra64[0], &tree_b64[0]);
	CHECK64(vfs_mount64(&extra64[0], spare[1], spare[0]) == -12);
	vfs_node_put64(spare[0]);
	vfs_node_put64(spare[1]);
	vfs_node_put64(data);
	vfs_node_put64(root_d);
	vfs_node_put64(root_c);
	vfs_node_put64(deep);
	return clean64(7);
}

int main(void)
{
	CHECK64(test_mount_rules64() == 0);
	CHECK64(test_walks64() == 0);
	CHECK64(test_walk_parent64() == 0);
	CHECK64(test_chdir64() == 0);
	CHECK64(test_covered_names64() == 0);
	CHECK64(test_mount_table_full64() == 0);
	puts("VFS: mount rules, walk, dot-dot, mount crossing, roots and references: PASS");
	return 0;
}
