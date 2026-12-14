#ifndef MOWKOW64_VFS64_H
#define MOWKOW64_VFS64_H

#include <stddef.h>
#include <stdint.h>

/* PATH_MAX counts the NUL; NAME_MAX counts UTF-8 bytes of one component.
 * A backend may impose a smaller name limit (FAT: FD64_NAME_MAX).
 */
#define VFS_PATH_MAX64 4096
#define VFS_NAME_MAX64 255

/* Cursor over a kernel-owned path snapshot; the text must outlive it.
 * `directory` records a trailing slash: the final component must resolve
 * to a directory.
 */
struct VFS_PATH64 {
	const char *cursor;
	int absolute;
	int directory;
};

/* Validate before any lookup: NULL is EINVAL, empty ENOENT, no NUL within
 * VFS_PATH_MAX64 bytes or a component over VFS_NAME_MAX64 ENAMETOOLONG,
 * malformed UTF-8 EILSEQ. Reads at most VFS_PATH_MAX64 bytes. Returns 0 or
 * negative errno; failure leaves *path unchanged.
 */
int vfs_path_begin64(struct VFS_PATH64 *path, const char *text);
/* Yield the next component, skipping repeated slashes. `.` and `..` are
 * yielded, not folded: the walker resolves them, since `file/.` must fail
 * with ENOTDIR and `..` must cross mount roots. The name is not
 * NUL-terminated. Returns 1 with name/length/final, or 0 when none remain.
 */
int vfs_path_next64(struct VFS_PATH64 *path, const char **name, size_t *length,
	int *final);

#define VFS_NODE_DIR64 1U
#define VFS_NODE_FILE64 2U
#define VFS_MOUNTS64 4

struct VFS_NODE64;
struct VFS_MOUNT64;

/* Task context; callbacks may sleep and take the backend's mutex.
 * lookup gets one NUL-terminated component of at most VFS_NAME_MAX64 bytes,
 * never "." (the walker handles it) and ".." only for a directory that is not
 * its mount's root. It returns a new reference or negative errno; a name the
 * backend cannot represent is EINVAL or ENAMETOOLONG. Optional release frees
 * a node whose last reference was dropped; it must not sleep or fail.
 */
struct VFS_NODE_OPS64 {
	int (*lookup)(struct VFS_NODE64 *dir, const char *name, struct VFS_NODE64 **out);
	void (*release)(struct VFS_NODE64 *node);
};

/* A referenced handle to one backend object. `identity` is unique and stable
 * within its mount while referenced; two nodes may name the same object, so
 * compare with vfs_node_same64(), never by pointer. references, mount, type
 * and identity are fixed while referenced except the irq-save count.
 * ponytail: no node cache, so a lookup allocates a fresh node; add one when
 * unlinked-but-open files need a single shared inode.
 */
struct VFS_NODE64 {
	unsigned int references;
	unsigned int type;
	uint64_t identity;
	struct VFS_MOUNT64 *mount;
	const struct VFS_NODE_OPS64 *ops;
};

/* Holds references to its root and, except for "/", the covered directory
 * in the parent mount.
 */
struct VFS_MOUNT64 {
	struct VFS_NODE64 *root;
	struct VFS_NODE64 *covered;
};

/* irq-safe reference counting. put calls release, if any, after the last
 * reference.
 */
void vfs_node_get64(struct VFS_NODE64 *node);
void vfs_node_put64(struct VFS_NODE64 *node);
int vfs_node_same64(const struct VFS_NODE64 *a, const struct VFS_NODE64 *b);
/* Boot/task context before any walk can observe the table; there is no
 * unmount yet. `root` must be a directory whose mount field already names
 * `mount`; covered is NULL for "/" (only once) and otherwise a directory of
 * an earlier mount. Takes its own references. Returns 0, EINVAL (NULL,
 * mismatched root, or covered in an unmounted tree), ENOTDIR, EBUSY (mount
 * already registered, a second "/", or covered is a mount root or already
 * covered) or ENOMEM (table full).
 */
int vfs_mount64(struct VFS_MOUNT64 *mount, struct VFS_NODE64 *root,
	struct VFS_NODE64 *covered);
/* New reference to the root of "/", or NULL before it is mounted. */
struct VFS_NODE64 *vfs_root64(void);
/* Resolve a kernel-owned path from borrowed root/cwd references; absolute
 * paths start at root, others at cwd. Every component but the last must be a
 * directory (ENOTDIR), as must the last with a trailing slash. ".." never
 * climbs above root or "/" and crosses mount roots upward; a lookup result
 * covered by a mount yields that mount's root. Returns 0 with a new reference
 * in *out, or the path or backend errno with no reference held.
 */
int vfs_walk64(struct VFS_NODE64 *root, struct VFS_NODE64 *cwd, const char *text,
	struct VFS_NODE64 **out);
/* Boot, after fd64_init(): mount the FAT32 root directory as "/". Entries are
 * reachable only in that root; lookups inside a FAT subdirectory are ENOTSUP.
 * Names longer than FD64_NAME_MAX - 1 bytes are ENAMETOOLONG, other names FAT
 * cannot store EINVAL. Node exhaustion is ENFILE.
 */
int vfs_fat_mount_root64(void);

#endif
