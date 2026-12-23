#ifndef MOWKOW64_VFS64_H
#define MOWKOW64_VFS64_H

#include <stddef.h>
#include <stdint.h>
#include <file_api64.h>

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
/* Lexically resolve `text` against `base`, a canonical absolute directory
 * ("" means "/"), into `out` (VFS_PATH_MAX64 bytes): "/"-separated names
 * without ".", ".." or empty components, "" for "/". ".." stops at "/".
 * Only valid for a path vfs_walk64() already resolved: with no symlinks
 * and mounts only on covered directories, the text names the same node.
 * Returns 0, a vfs_path_begin64() error, or ENAMETOOLONG; out may hold a
 * partial result on failure.
 */
int vfs_path_join64(char *out, const char *base, const char *text);

#define VFS_NODE_DIR64 1U
#define VFS_NODE_FILE64 2U
#define VFS_MOUNTS64 4
/* Identities are unique across mounts: FAT stays below 1 << 60, /dev, ext2 and
 * tmpfs set bits 61, 62 and 63. Console stdio reports the tty's.
 */
#define VFS_DEV_IDENTITY64 (1ULL << 61)
#define VFS_TTY_IDENTITY64 (VFS_DEV_IDENTITY64 + 2)

struct VFS_NODE64;
struct VFS_MOUNT64;
struct UNIX_FILE64;

/* Task context; callbacks may sleep and take the backend's mutex.
 * lookup gets one NUL-terminated component of at most VFS_NAME_MAX64 bytes,
 * never "." (the walker handles it) and ".." only for a directory that is not
 * its mount's root. It returns a new reference or negative errno other than
 * EISDIR; a name the backend cannot represent is EINVAL or ENAMETOOLONG.
 * stat writes a fresh metadata snapshot only on success (FAT's root reports
 * identity 0; other identities are unique across mounts). Optional release
 * frees a node whose last reference was dropped; it must not sleep or fail,
 * since an OFD may drop it under irq-save.
 * open, on a directory, opens or creates `name` (same rules as lookup) into a
 * reserved OFD whose access bits are set, with fd64_open_checked()'s flags
 * and errors in one backend transaction, so EXCL creation cannot race; an
 * existing directory is EISDIR (EEXIST with EXCL). On success it may replace
 * file->ops and store a node reference in file->node that the OFD releases;
 * failure leaves the OFD unchanged. Missing open is ENOTSUP.
 * The name operations change one directory, or two of the same mount, in one
 * backend transaction; names follow lookup's rules and missing ones are
 * ENOTSUP. mkdir makes an empty directory (EEXIST). remove drops a name:
 * rmdir with `directory` (ENOTDIR, ENOTEMPTY, EBUSY while a node names the
 * directory), else unlink (EISDIR); a file a node still names keeps its
 * data until the last one goes. link names the file `node` in `dir` (EPERM
 * for a directory, EEXIST, EMLINK). rename moves `name` to `target` in `to`,
 * replacing a file, or an empty directory with a directory: ENOTDIR, EISDIR,
 * ENOTEMPTY, EBUSY, EINVAL for a directory into itself or below; a second
 * name of the same file is left alone.
 */
struct VFS_NODE_OPS64 {
	int (*lookup)(struct VFS_NODE64 *dir, const char *name, struct VFS_NODE64 **out);
	int (*stat)(struct VFS_NODE64 *node, struct FILE_INFO64 *info);
	void (*release)(struct VFS_NODE64 *node);
	int (*open)(struct VFS_NODE64 *dir, const char *name, unsigned int flags,
		struct UNIX_FILE64 *file);
	int (*mkdir)(struct VFS_NODE64 *dir, const char *name);
	int (*remove)(struct VFS_NODE64 *dir, const char *name, int directory);
	int (*link)(struct VFS_NODE64 *node, struct VFS_NODE64 *dir, const char *name);
	int (*rename)(struct VFS_NODE64 *dir, const char *name, struct VFS_NODE64 *to,
		const char *target);
};

/* A referenced handle to one backend object. `identity` is unique and stable
 * within its mount while referenced; two nodes may name the same object, so
 * compare with vfs_node_same64(), never by pointer. references, mount, type
 * and identity are fixed while referenced except the irq-save count.
 * NOTE: no node cache, so a lookup allocates a fresh node; add one when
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
/* vfs_mount64() on the directory `path` names: "/" mounts the first root, any
 * other path must resolve (EIO before "/" is mounted, else walk errors).
 */
int vfs_mount_at64(struct VFS_MOUNT64 *mount, struct VFS_NODE64 *root, const char *path);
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
/* Walk all but the last component, for operations that create or replace
 * a name. On success *parent is a new directory reference and `name` (at
 * least VFS_NAME_MAX64 + 1 bytes) the NUL-terminated last component, not yet
 * looked up. A path without a plain last name ("/", ".", "..", or a trailing
 * slash) is EISDIR; other errors match vfs_walk64().
 */
int vfs_walk_parent64(struct VFS_NODE64 *root, struct VFS_NODE64 *cwd, const char *text,
	struct VFS_NODE64 **parent, char *name);
/* Process-path helpers: absolute paths start at "/", relative ones at cwd,
 * a borrowed reference or NULL for "/". Before "/" is mounted they are EIO.
 */
/* Resolve and stat: 0 or errno, *info only on success. */
int vfs_stat_path64(struct VFS_NODE64 *cwd, const char *text, struct FILE_INFO64 *info);
/* Make the directory `text` names the new working directory. *cwd and
 * cwd_path (VFS_PATH_MAX64 bytes, "" for "/") are the caller's pair; on
 * success the old reference is released and cwd_path holds the canonical
 * text. ENOTDIR for a non-directory, ENAMETOOLONG if that text would not
 * fit, else walk errors. Failure changes neither.
 */
int vfs_chdir64(struct VFS_NODE64 **cwd, char *cwd_path, const char *text);
/* UNIX OPEN: resolve `text` like the process-path helpers and let the parent
 * directory's open callback fill the reserved OFD. A name that does not end
 * in a plain component opens a directory: EISDIR (EEXIST with EXCL), and a
 * missing one with CREATE is EISDIR.
 * NOTE: the last name goes to the parent's open, not through lookup, so a
 * mount covering it is not entered; mounts cover only directories, which
 * every open refuses the same way.
 */
int vfs_open_path64(struct VFS_NODE64 *cwd, struct UNIX_FILE64 *file, const char *text,
	unsigned int flags);
#define VFS_UNLINK64 0U
#define VFS_RMDIR64 1U
#define VFS_MKDIR64 2U
#define VFS_RENAME64 3U
#define VFS_LINK64 4U
/* UNIX name changes, resolved like the process-path helpers: UNLINK, RMDIR
 * and MKDIR name `text`; RENAME moves `text` to `target`, LINK names the
 * file `text` as `target`, both on one mount (EXDEV). A path without a plain
 * last name ("/", ".", "..", a trailing slash) is EISDIR for UNLINK, EEXIST
 * for MKDIR and a LINK target, else EINVAL. RMDIR and either name of RENAME
 * are EBUSY when a mount covers them. Then the backend's errors.
 */
int vfs_change_path64(struct VFS_NODE64 *cwd, unsigned int op, const char *text,
	const char *target);
/* Boot, after fd64_init(): mount the FAT32 root directory on `path`. Entries are
 * reachable only in that root; lookups inside a FAT subdirectory are ENOTSUP
 * (".." of a root entry is the root). Names longer than FD64_NAME_MAX - 1
 * bytes are ENAMETOOLONG, other names FAT cannot store EINVAL. Node
 * exhaustion is ENFILE. FAT OFDs keep the default ops and no node.
 */
int vfs_fat_mount64(const char *path);
/* Boot, after "/" is mounted: mount the in-memory tmpfs on the "/tmp"
 * directory. Returns 0, walk errors (ENOENT without the directory) or
 * vfs_mount64() errors; the system runs without /tmp on failure.
 */
int vfs_tmpfs_mount64(void);
/* Boot, after "/" is mounted: mount the device files null, tty and console on
 * the "/dev" directory. Same errors as tmpfs; the system runs without /dev.
 */
int vfs_devfs_mount64(void);
/* Boot, after block64_init(): mount the first MBR slice of type 0x83 as ext2
 * on `path`. ENODEV without such a slice, EINVAL/
 * ENOTSUP/EIO for a superblock outside the supported format, EBUSY when
 * mounted, else walk or vfs_mount64() errors. A cleanly unmounted volume is
 * marked dirty and mounted read-write; any other stays read-only (EROFS).
 */
int vfs_ext2_mount64(const char *path);
/* Task context, at shutdown: mark a read-write ext2 clean, flush, and seal
 * it read-only. 0, also when it was never writable, or EIO (power must stay
 * on; the volume is left marked with errors for host fsck).
 */
int vfs_ext2_shutdown64(void);

#endif
