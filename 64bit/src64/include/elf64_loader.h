#ifndef MOWKOW64_ELF64_LOADER_H
#define MOWKOW64_ELF64_LOADER_H

#include <process64.h>

struct UNIX_FILE64;

/* Load into an empty inactive space through owned backing aliases. On failure,
 * the caller destroys the space before freeing any retained backing/snapshot.
 * Does not activate a root or write through user virtual addresses.
 * The legacy launcher names a FAT-root file.
 */
int elf64_prepare_image(const char *path, struct PROCESS64 *process);
/* UNIX v1 image for exec; never infer the entry convention. `file` is a
 * readable OFD at offset 0 that only the caller can reach; it stays open.
 */
int elf64_prepare_unix64(struct UNIX_FILE64 *file, struct PROCESS_IMAGE64 *image);

#endif
