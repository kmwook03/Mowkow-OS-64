/* What lwIP asks of a compiler and a system. */
#ifndef MOWKOW64_LWIP_CC_H
#define MOWKOW64_LWIP_CC_H

#include <net64.h>
#include <stddef.h>
#include <stdint.h>

#define LWIP_NO_INTTYPES_H 1
#define LWIP_NO_LIMITS_H 1
#define LWIP_NO_UNISTD_H 1
#define LWIP_NO_CTYPE_H 1
#define SSIZE_MAX INT64_MAX
typedef int64_t ssize_t;
/* The kernel's stddef.h has none. */
typedef __PTRDIFF_TYPE__ ptrdiff_t;
/* Only netif_find() calls it, which nothing here does: the linker drops both. */
int atoi(const char *text);
#define LWIP_PLATFORM_DIAG(text)
#define LWIP_PLATFORM_ASSERT(text)

#endif
