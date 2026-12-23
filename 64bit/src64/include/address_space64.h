#ifndef MOWKOW64_ADDRESS_SPACE64_H
#define MOWKOW64_ADDRESS_SPACE64_H

#include <user_layout64.h>

#define USER_READ64 1U
#define USER_WRITE64 2U
#define USER_EXEC64 4U
#define USER_VMA_LIMIT64 256U

struct ADDRESS_SPACE64;

/* Stable-address owner descriptor; never copy/move it while referenced.
 * Mapping refs and transient pins prevent free. The owner retries a failed
 * free after releasing its mappings/pins; unpin never frees implicitly.
 */
struct USER_BACKING64 {
	uintptr_t kernel_address;
	uintptr_t physical;
	size_t size;
	unsigned int pins;
	int busy;
};

struct USER_PAGE64 {
	uintptr_t physical;
	uintptr_t kernel_address;
	unsigned int permissions;
	/* See address_space_serial64(). */
	uint64_t born;
};

/* Single CPU, task context, one lifecycle owner per space. No IRQ callers
 * except activate. Short IRQ-save state changes protect lifecycle claims;
 * allocation, table work and copies run outside those guards.
 */
int address_space_init64(void);
/* *space must start NULL. On failure it is NULL after successful rollback,
 * otherwise a retained, unusable handle that destroy must retry.
 */
int address_space_create64(struct ADDRESS_SPACE64 **space);
int address_space_destroy64(struct ADDRESS_SPACE64 **space);
/* Retain the space across preemption or I/O: destroy and setup's map calls
 * return -EBUSY until all pins are returned. A pin freezes neither bytes nor
 * the mmap window, whose mappings may go or change meanwhile. No sleeping.
 */
int address_space_pin64(struct ADDRESS_SPACE64 *space);
int address_space_unpin64(struct ADDRESS_SPACE64 *space);
/* Grows with every mapping placed in the window. A mapping whose `born` is
 * larger than an earlier result did not exist then. IRQ-safe.
 */
uint64_t address_space_serial64(const struct ADDRESS_SPACE64 *space);
/* Eager private copy, including R/RX, preserving VA/permissions/holes and
 * aliases within one backing. Source must be current or quiesced by its owner.
 * IRQs must be enabled; source stays pinned through copy and rollback. Result
 * starts NULL; failure can retain an unusable handle for destroy to retry.
 * Borrowed physical mappings cannot be cloned (-ENOTSUP). No user entry or FD
 * inheritance is performed. Shared mappings keep their backing. The caller
 * keeps the mmap window of `source` from changing.
 */
int address_space_clone64(struct ADDRESS_SPACE64 *source, struct ADDRESS_SPACE64 **result);
/* Inactive spaces only. Exact page-aligned, nonempty spans; no replacement,
 * W+X, guards, MMIO, or executable heap/stack. Preflight precedes all writes.
 * This low-level borrowed mapping does not retain physical storage. Its owner
 * must keep it alive until destroy. Process mappings use map_backing instead.
 */
int address_space_map64(struct ADDRESS_SPACE64 *space, uintptr_t address,
	uintptr_t physical, size_t size, unsigned int permissions);
/* Retain backing, recording a VMA with checked offset/length. Adjacent spans
 * with identical backing/permissions/offset progression coalesce. No mutation
 * on collision, VMA exhaustion (-ENOMEM), bad ranges or failed pin.
 */
int address_space_map_backing64(struct ADDRESS_SPACE64 *space, uintptr_t address,
	struct USER_BACKING64 *backing, size_t offset, size_t size, unsigned int permissions);
/* The mmap window. Unlike the calls above these take a live space, whose other
 * threads may run or be in I/O; the caller serializes them against each other
 * and clone. Every change is a single step for the rest of the system.
 *
 * Zeroed backing with one pin of the caller's, who returns it when done; the
 * last pin frees the backing. -ENOMEM also beyond 256 MiB in the whole system.
 */
int address_space_backing64(size_t size, struct USER_BACKING64 **result);
/* Frees what has no pins left, retrying earlier failures. */
int address_space_reclaim64(void);
#define USER_MAP_SHARED64 1U
#define USER_MAP_FIXED64 2U
#define USER_MAP_READ_ONLY64 4U
/* Permissions may be 0: reserved, inaccessible. FIXED replaces what is at
 * `address`, otherwise that is a hint and *result the place. Shared mappings
 * survive clone and are never executable. READ_ONLY ones refuse to be made
 * writable, -EACCES. -ENOMEM: no room, 256 mappings, or
 * more than 64 MiB of backing in this space.
 */
int address_space_place64(struct ADDRESS_SPACE64 *space, uintptr_t address,
	struct USER_BACKING64 *backing, size_t offset, size_t size,
	unsigned int permissions, unsigned int flags, uintptr_t *result);
/* Holes are fine. The backing goes with its last mapping: reclaim. */
int address_space_unmap64(struct ADDRESS_SPACE64 *space, uintptr_t address, size_t size);
/* What is mapped at `address`: its backing if that is shared, else NULL, with
 * the offset there and the bytes that follow. -ENOMEM: nothing.
 */
int address_space_shared64(struct ADDRESS_SPACE64 *space, uintptr_t address,
	struct USER_BACKING64 **backing, size_t *offset, size_t *size);
/* -ENOMEM if part of the range is not mapped. */
int address_space_protect64(struct ADDRESS_SPACE64 *space, uintptr_t address,
	size_t size, unsigned int permissions);
/* Byte address translation with leaf permissions; never validates a kernel
 * alias as a user address. Zero-sized validation is -22; syscall-specific
 * zero-size semantics belong at the syscall boundary.
 */
int address_space_query64(const struct ADDRESS_SPACE64 *space, uintptr_t address,
	struct USER_PAGE64 *page);
int address_space_validate64(const struct ADDRESS_SPACE64 *space, uintptr_t address,
	size_t size, unsigned int access);
/* IRQs must already be disabled. NULL selects the prepared kernel root.
 * No allocation, sleeping, freeing, or legacy-root fallback on this path.
 */
int address_space_activate64(struct ADDRESS_SPACE64 *space);
/* IRQ-off exec commit: reject any outstanding old/new lease before switching. */
int address_space_replace64(struct ADDRESS_SPACE64 *old, struct ADDRESS_SPACE64 *next);
/* Page-multiple size, zero-filled before return; output must start all zero.
 * Failed frees preserve the whole descriptor for a bounded caller retry.
 */
int user_backing_alloc64(struct USER_BACKING64 *backing, size_t size);
int user_backing_free64(struct USER_BACKING64 *backing);
int user_backing_pin64(struct USER_BACKING64 *backing);
int user_backing_unpin64(struct USER_BACKING64 *backing);
/* After final code writes and before publication. Handles distinct user and
 * kernel aliases; validates a nonempty subset of this backing.
 */
int user_backing_sync_code64(const struct USER_BACKING64 *backing,
	size_t offset, size_t size);

#endif
