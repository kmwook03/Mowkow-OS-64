/* Shared mappings of regular files, over any backend with positional I/O. */
#include <file_map64.h>
#include <kstring64.h>
#include <vfs64.h>

#define FILE_MAPS64 64

/* Free without a backing. */
struct FILE_MAP64 {
	uint64_t identity;
	/* Of the file, when it was last found. */
	uint64_t size;
	/* One pin is the map's. */
	struct USER_BACKING64 *backing;
	/* A private OFD, writable once that of any mapping was. */
	struct UNIX_FILE64 file;
};

static struct MUTEX64 file_maps_mutex64;
static struct FILE_MAP64 file_maps64[FILE_MAPS64];
static unsigned int file_maps_used64;

int file_map_regular64(const struct UNIX_FILE64 *file)
{
	return file->ops != NULL && file->ops->truncate != NULL && file->ops->read_at != NULL;
}

int file_map_lock64(void) { return mutex64_lock(&file_maps_mutex64) == 0 ? 0 : -5; }
void file_map_unlock64(void) { (void) mutex64_unlock(&file_maps_mutex64); }

int file_map_find64(const struct UNIX_FILE64 *file, struct FILE_MAP64 **map)
{
	struct FILE_INFO64 info;
	int status;

	*map = NULL;
	if (file_maps_used64 == 0) { return 0; }
	status = file->ops->stat((struct UNIX_FILE64 *) file, &info);
	for (unsigned int i = 0; i < FILE_MAPS64 && status == 0; i++) {
		if (file_maps64[i].backing != NULL && file_maps64[i].identity == info.identity64) {
			*map = &file_maps64[i];
			file_maps64[i].size = info.size64;
		}
	}
	return status;
}

/* The part of a transfer that the backing holds. */
static size_t overlap64(const struct FILE_MAP64 *map, size_t size, uint64_t offset)
{
	if (map == NULL || offset >= map->backing->size) { return 0; }
	return size < map->backing->size - offset ? size : map->backing->size - (size_t) offset;
}

static uint8_t *bytes64(const struct FILE_MAP64 *map, uint64_t offset)
{
	return (uint8_t *) map->backing->kernel_address + offset;
}

void file_map_read64(const struct FILE_MAP64 *map, void *buffer, size_t size, uint64_t offset)
{
	size = overlap64(map, size, offset);
	if (size != 0) { memcpy(buffer, bytes64(map, offset), size); }
}

void file_map_resize64(struct FILE_MAP64 *map, uint64_t size)
{
	uint64_t end = map == NULL ? 0 : size < map->size ? size : map->size;
	size_t tail = overlap64(map, SIZE_MAX, end);

	/* What lay beyond the end was never part of the file. */
	if (tail != 0) { memset(bytes64(map, end), 0, tail); }
	if (map != NULL) { map->size = size; }
}

void file_map_write64(struct FILE_MAP64 *map, const void *buffer, size_t size, uint64_t offset)
{
	if (map != NULL && offset + size > map->size) { file_map_resize64(map, offset + size); }
	size = overlap64(map, size, offset);
	if (size != 0) { memcpy(bytes64(map, offset), buffer, size); }
}

/* All of it: a short transfer here is an error. */
static int transfer64(struct UNIX_FILE64 *file, uint8_t *input, const uint8_t *output,
	size_t size, uint64_t offset)
{
	for (size_t done = 0; done < size;) {
		int64_t moved = input != NULL ?
			file->ops->read_at(file, input + done, size - done, (int64_t) (offset + done)) :
			file->ops->write_at(file, output + done, size - done, (int64_t) (offset + done));

		if (moved <= 0) { return moved < 0 ? (int) moved : -5; }
		done += (size_t) moved;
	}
	return 0;
}

/* There is no dirty bit, so the file tells what changed. Whole pages. */
static int write_back64(struct FILE_MAP64 *map, uint64_t from, uint64_t to)
{
	static uint8_t page[USER_PAGE_SIZE64];
	struct UNIX_FILE64 *file = &map->file;
	struct FILE_INFO64 info;
	int status;

	if (!(file->flags & PROCESS_FILE_WRITE64)) { return 0; }
	status = file->ops->stat(file, &info);
	if (status == 0 && to > info.size64) { to = info.size64; }
	for (; status == 0 && from < to; from += USER_PAGE_SIZE64) {
		size_t size = to - from < USER_PAGE_SIZE64 ? (size_t) (to - from) : USER_PAGE_SIZE64;

		status = transfer64(file, page, NULL, size, from);
		if (status == 0 && memcmp(page, bytes64(map, from), size) != 0) {
			status = transfer64(file, NULL, bytes64(map, from), size, from);
		}
	}
	return status;
}

int file_map_sync64(struct FILE_MAP64 *map)
{
	return map == NULL ? 0 : write_back64(map, 0, map->backing->size);
}

int file_map_open64(struct UNIX_FILE64 *file, uint64_t end, struct USER_BACKING64 **backing)
{
	struct FILE_MAP64 *map;
	struct FILE_INFO64 info;
	uint64_t size;
	int status = file_map_find64(file, &map);

	if (status == 0) { status = file->ops->stat(file, &info); }
	if (status != 0) { return status; }
	size = ((uint64_t) info.size64 + USER_PAGE_SIZE64 - 1) & ~(uint64_t) (USER_PAGE_SIZE64 - 1);
	if (end > size) { return -6; }
	if (map == NULL) {
		for (map = file_maps64; map->backing != NULL; map++) {
			if (map == &file_maps64[FILE_MAPS64 - 1]) { return -12; }
		}
		status = address_space_backing64(size, &map->backing);
		if (status != 0) { return status; }
		status = transfer64(file, bytes64(map, 0), NULL, info.size64, 0);
		if (status != 0) {
			(void) user_backing_unpin64(map->backing);
			map->backing = NULL;
			return status;
		}
		map->identity = info.identity64;
		map->file = (struct UNIX_FILE64) {
			.references = 1, .ops = file->ops, .handle = file->handle, .node = file->node,
		};
		if (map->file.node != NULL) { vfs_node_get64(map->file.node); }
		file_maps_used64++;
	}
	if (end > map->backing->size) { return -12; }
	map->file.flags |= file->flags & PROCESS_FILE_WRITE64;
	*backing = map->backing;
	return 0;
}

int file_map_msync64(const struct USER_BACKING64 *backing, size_t offset, size_t size,
	int durable)
{
	for (unsigned int i = 0; i < FILE_MAPS64; i++) {
		struct FILE_MAP64 *map = &file_maps64[i];
		int status;

		if (map->backing != backing) { continue; }
		status = write_back64(map, offset, offset + size);
		return status != 0 || !durable ? status : map->file.ops->sync(&map->file);
	}
	return 0;
}

void file_map_reclaim64(void)
{
	if (file_maps_used64 != 0 && file_map_lock64() == 0) {
		for (unsigned int i = 0; i < FILE_MAPS64; i++) {
			struct FILE_MAP64 *map = &file_maps64[i];

			/* Only file_map_open64() could add a pin to a last one. */
			if (map->backing == NULL || map->backing->pins != 1 ||
				file_map_sync64(map) != 0) { continue; }
			(void) user_backing_unpin64(map->backing);
			process_file_close_private64(&map->file);
			memset(map, 0, sizeof(*map));
			file_maps_used64--;
		}
		file_map_unlock64();
	}
	(void) address_space_reclaim64();
}

int file_map_flush64(void)
{
	int status = file_map_lock64();

	if (status != 0) { return status; }
	for (unsigned int i = 0; i < FILE_MAPS64; i++) {
		int error;

		if (file_maps64[i].backing == NULL) { continue; }
		error = file_map_sync64(&file_maps64[i]);
		if (status == 0) { status = error; }
	}
	file_map_unlock64();
	return status;
}
