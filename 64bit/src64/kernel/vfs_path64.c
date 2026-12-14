/* Lexical path validation and component iteration; no filesystem access. */
#include <kstring64.h>
#include <stdint.h>
#include <utf864.h>
#include <vfs64.h>

int vfs_path_begin64(struct VFS_PATH64 *path, const char *text)
{
	size_t length;
	size_t offset;
	size_t consumed;
	size_t run = 0;
	uint32_t unicode;

	if (path == NULL || text == NULL) { return -22; }
	for (length = 0; length < VFS_PATH_MAX64 && text[length] != '\0'; length++) {
		run = text[length] == '/' ? 0 : run + 1;
		if (run > VFS_NAME_MAX64) { return -36; }
	}
	if (length == VFS_PATH_MAX64) { return -36; }
	if (length == 0) { return -2; }
	/* '/' is ASCII, so a valid whole path means valid components. */
	for (offset = 0; offset < length; offset += consumed) {
		if (utf8_decode64(text + offset, length - offset, &unicode, &consumed) != 0) {
			return -84;
		}
	}
	path->cursor = text;
	path->absolute = text[0] == '/';
	path->directory = text[length - 1] == '/';
	return 0;
}

int vfs_path_next64(struct VFS_PATH64 *path, const char **name, size_t *length,
	int *final)
{
	const char *start = path->cursor;
	const char *end;

	while (*start == '/') { start++; }
	if (*start == '\0') {
		path->cursor = start;
		return 0;
	}
	for (end = start; *end != '\0' && *end != '/'; end++) { }
	path->cursor = end;
	*name = start;
	*length = (size_t) (end - start);
	while (*end == '/') { end++; }
	*final = *end == '\0';
	return 1;
}

int vfs_path_join64(char *out, const char *base, const char *text)
{
	struct VFS_PATH64 path;
	const char *name;
	size_t length;
	size_t used;
	int final;
	int status = vfs_path_begin64(&path, text);

	if (status != 0) { return status; }
	used = path.absolute || base[0] == '\0' ? 0 : strlen(base);
	if (used >= VFS_PATH_MAX64) { return -36; }
	memcpy(out, base, used);
	while (vfs_path_next64(&path, &name, &length, &final) == 1) {
		if (length == 1 && name[0] == '.') { continue; }
		if (length == 2 && name[0] == '.' && name[1] == '.') {
			while (used > 0 && out[--used] != '/') { }
			continue;
		}
		/* '/' + name + NUL must fit. */
		if (length + 2 > VFS_PATH_MAX64 - used) { return -36; }
		out[used++] = '/';
		memcpy(out + used, name, length);
		used += length;
	}
	out[used] = '\0';
	return 0;
}
