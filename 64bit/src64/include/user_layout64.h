#ifndef MOWKOW64_USER_LAYOUT64_H
#define MOWKOW64_USER_LAYOUT64_H

#include <memory64.h>

#define USER_PAGE_SIZE64 0x1000ULL
#define USER_IMAGE_BASE64 0x00400000ULL
#define USER_IMAGE_END64 0x00800000ULL
#define USER_HEAP_BASE64 0x100000000ULL
#define USER_HEAP_END64 0x100100000ULL
#define USER_STACK_GUARD64 0x1001ff000ULL
#define USER_STACK_BASE64 0x100200000ULL
#define USER_STACK_END64 0x100300000ULL
#define USER_STACK_GUARD_END64 0x100301000ULL
#define UNIX_HEAP_BASE64 0x110000000ULL
#define UNIX_HEAP_SIZE64 0x800000ULL
/* Where mmap places things. Leaf tables appear as mappings need them. */
#define UNIX_MAP_BASE64 0x120000000ULL
#define UNIX_MAP_END64 0x130000000ULL
#define UNIX_MAP_TABLES64 128U
/* Init, a shell, a pipeline of eight and the image that each one's exec
 * prepares beside its old one, with some left for other windows.
 */
#define USER_SPACE_LIMIT64 24U

_Static_assert(UNIX_HEAP_BASE64 >= USER_STACK_GUARD_END64 &&
	UNIX_HEAP_SIZE64 % USER_PAGE_SIZE64 == 0 &&
	UNIX_HEAP_SIZE64 <= (1ULL << 39) - UNIX_HEAP_BASE64,
	"UNIX arena separated from legacy heap and stack");

_Static_assert(UNIX_MAP_BASE64 >= UNIX_HEAP_BASE64 + UNIX_HEAP_SIZE64 &&
	UNIX_MAP_END64 - UNIX_MAP_BASE64 == (uint64_t) UNIX_MAP_TABLES64 << 21 &&
	(UNIX_MAP_BASE64 >> 30) == 4 && ((UNIX_MAP_END64 - 1) >> 30) == 4,
	"mmap window beside the arena, in the same GiB");

_Static_assert(USER_PAGE_SIZE64 == MEMMAN64_PAGE_SIZE, "user/allocator page size");
_Static_assert(((USER_IMAGE_BASE64 | USER_IMAGE_END64 | USER_HEAP_BASE64 |
	USER_HEAP_END64 | USER_STACK_GUARD64 | USER_STACK_BASE64 |
	USER_STACK_END64 | USER_STACK_GUARD_END64) & (USER_PAGE_SIZE64 - 1)) == 0,
	"user page alignment");
_Static_assert(USER_IMAGE_END64 - USER_IMAGE_BASE64 == 0x400000,
	"four MiB image window");
_Static_assert(USER_IMAGE_END64 <= MEMMAN64_POOL_START &&
	MEMMAN64_POOL_START < MEMMAN64_POOL_END &&
	MEMMAN64_POOL_END <= USER_HEAP_BASE64, "user windows separate from backing");
_Static_assert(MEMMAN64_EARLY_END <= 0x40000000ULL, "pool within mapped GiB");
_Static_assert(USER_IMAGE_BASE64 < USER_IMAGE_END64 &&
	USER_IMAGE_END64 <= USER_HEAP_BASE64 && USER_HEAP_BASE64 >= (1ULL << 32),
	"image/identity/heap separation");
_Static_assert(USER_HEAP_END64 - USER_HEAP_BASE64 == 0x100000 &&
	USER_STACK_END64 - USER_STACK_BASE64 == 0x100000, "heap and stack sizes");
_Static_assert(USER_HEAP_BASE64 < USER_HEAP_END64 &&
	USER_HEAP_END64 <= USER_STACK_GUARD64 &&
	USER_STACK_BASE64 - USER_STACK_GUARD64 == USER_PAGE_SIZE64 &&
	USER_STACK_BASE64 < USER_STACK_END64 &&
	USER_STACK_GUARD_END64 - USER_STACK_END64 == USER_PAGE_SIZE64 &&
	USER_STACK_GUARD_END64 < (1ULL << 39), "guards and canonical endpoints");

#endif
