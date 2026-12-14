#ifndef MOWKOW64_VFS64_H
#define MOWKOW64_VFS64_H

#include <stddef.h>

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

#endif
