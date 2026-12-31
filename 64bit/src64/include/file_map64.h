#ifndef MOWKOW64_FILE_MAP64_H
#define MOWKOW64_FILE_MAP64_H

#include <address_space64.h>
#include <process_file64.h>

/* Shared mappings of regular files. The first one reads the whole file into a
 * backing of its own, which every later one shares, by the file's identity.
 * What programs store there reaches the file by msync, fsync, and when the
 * last mapping is gone; read, write and truncate see and change it at once.
 *
 * Task context. The lock comes after an OFD's mutex and before the backend's
 * and an image's mm_mutex; it covers each transfer of a regular file together
 * with its effect here.
 * NOTE: one lock for all regular files, held while a file is loaded; one per
 * file if that wait shows.
 */
struct FILE_MAP64;

/* Has data that can be mapped. */
int file_map_regular64(const struct UNIX_FILE64 *file);
int file_map_lock64(void);
void file_map_unlock64(void);
/* The caller holds the lock for all of these. *map is NULL without mappings. */
int file_map_find64(const struct UNIX_FILE64 *file, struct FILE_MAP64 **map);
/* After a transfer of the file at `offset`. A NULL map is fine from here on. */
void file_map_read64(const struct FILE_MAP64 *map, void *buffer, size_t size, uint64_t offset);
void file_map_write64(struct FILE_MAP64 *map, const void *buffer, size_t size, uint64_t offset);
/* After the file was resized. */
void file_map_resize64(struct FILE_MAP64 *map, uint64_t size);
/* Write what differs back to the file. */
int file_map_sync64(struct FILE_MAP64 *map);
/* The backing of the file up to `end`, borrowed while the lock is held: place
 * it. The file may be closed after that. -ENXIO beyond the file's last page,
 * -ENOMEM beyond what is mapped already: a file does not grow while mapped.
 */
int file_map_open64(struct UNIX_FILE64 *file, uint64_t end, struct USER_BACKING64 **backing);
/* msync of whole pages of a backing; others than files' have nothing to do.
 * `durable` also flushes the device.
 */
int file_map_msync64(const struct USER_BACKING64 *backing, size_t offset, size_t size,
	int durable);

/* Without the lock. Give up what is not mapped any more, then reclaim backing.
 * What cannot be written stays, is found by the next mapping of the file, and
 * is tried again each time.
 */
void file_map_reclaim64(void);
/* At shutdown, before sealing volumes. Retain mappings for retry on error. */
int file_map_flush64(void);

#endif
