#ifndef MOWKOW64_NANO_UNIX_FILES64_H
#define MOWKOW64_NANO_UNIX_FILES64_H

#include <stdio.h>

#define NANO_FILE_LIMIT64 65536

/* Consumes a freshly opened descriptor, including on failure. The single
 * editor reads and closes the returned stream before starting another read.
 */
FILE *nano_snapshot64(int fd);
/* Whole serialized buffer, including CRLF. A failed overwrite can leave
 * a prefix on disk. Only a successful return permits clearing modified.
 */
int nano_overwrite64(const char *path, const void *bytes, size_t size);

#endif
