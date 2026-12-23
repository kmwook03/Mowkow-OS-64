#include <address_space64.h>
#include <arch/address_space64.h>
#include <arch/platform64.h>
#include <kstring64.h>

enum AS_STATE64 { AS_FREE64, AS_BUSY64, AS_READY64, AS_REAP64 };

struct USER_VMA64 {
	uintptr_t address;
	uintptr_t physical;
	size_t size;
	size_t offset;
	unsigned int permissions;
	int shared;
	/* Never to be made writable. */
	int read_only;
	uint64_t born;
	struct USER_BACKING64 *backing;
};

struct ADDRESS_SPACE64 {
	struct AS_TABLES64 tables;
	enum AS_STATE64 state;
	unsigned int pins;
	unsigned int vma_count;
	uint64_t serial;
	struct USER_VMA64 vmas[USER_VMA_LIMIT64];
};

/* Backing of mmap and of clones: it belongs to its pins, not to a process.
 * What a program is prepared from remains process-owned instead.
 */
#define MAP_BACKINGS64 1024U
#define MAP_TOTAL64 0x10000000ULL
#define MAP_SPACE64 0x4000000ULL
enum BACKING_STATE64 { BACKING_FREE64, BACKING_BUSY64, BACKING_READY64 };
struct MAP_BACKING64 {
	struct USER_BACKING64 backing;
	enum BACKING_STATE64 state;
};
static struct MAP_BACKING64 backings64[MAP_BACKINGS64];

static struct ADDRESS_SPACE64 spaces64[USER_SPACE_LIMIT64];
static struct ADDRESS_SPACE64 kernel_space64;
static struct ADDRESS_SPACE64 *active_space64;

static int owned_space64(const struct ADDRESS_SPACE64 *space)
{
	for (unsigned int i = 0; i < USER_SPACE_LIMIT64; i++) {
		if (space == &spaces64[i]) { return 1; }
	}
	return 0;
}

static int page_span64(uintptr_t base, size_t size)
{
	return size != 0 && ((base | size) & (USER_PAGE_SIZE64 - 1)) == 0 &&
		size <= UINTPTR_MAX - base;
}

static int pool_span64(uintptr_t physical, size_t size)
{
	return page_span64(physical, size) && physical >= MEMMAN64_EARLY_START &&
		physical < MEMMAN64_EARLY_END && size <= MEMMAN64_EARLY_END - physical;
}

static int window_span64(uintptr_t base, size_t size)
{
	return base >= UNIX_MAP_BASE64 && base < UNIX_MAP_END64 && size != 0 &&
		size <= UNIX_MAP_END64 - base;
}

static int user_span64(uintptr_t base, size_t size)
{
	if (size == 0 || size > UINTPTR_MAX - base) { return 0; }
	return (base >= USER_IMAGE_BASE64 && base < USER_IMAGE_END64 &&
		size <= USER_IMAGE_END64 - base) ||
		(base >= USER_HEAP_BASE64 && base < USER_HEAP_END64 &&
		size <= USER_HEAP_END64 - base) ||
		(base >= UNIX_HEAP_BASE64 && base < UNIX_HEAP_BASE64 + UNIX_HEAP_SIZE64 &&
		size <= UNIX_HEAP_BASE64 + UNIX_HEAP_SIZE64 - base) ||
		(base >= USER_STACK_BASE64 && base < USER_STACK_END64 &&
		size <= USER_STACK_END64 - base) || window_span64(base, size);
}

static void state_set64(struct ADDRESS_SPACE64 *space, enum AS_STATE64 state)
{
	uint64_t irq = platform_irq_save64();

	space->state = state;
	platform_irq_restore64(irq);
}

/* The root is freed last. On error the unreleased table and all ancestors
 * remain recorded; the space stays unpublished and cannot be activated.
 */
static int tables_free64(struct ADDRESS_SPACE64 *space)
{
	for (unsigned int i = AS_TABLES_MAX64; i > 0; i--) {
		uintptr_t alias = space->tables.page[i - 1];
		int status;

		if (alias == 0) { continue; }
		status = memman64_free_4k(&memman64, alias, USER_PAGE_SIZE64);
		if (status != 0) { return status; }
		space->tables.page[i - 1] = 0;
	}
	return 0;
}

static int tables_create64(struct ADDRESS_SPACE64 *space)
{
	unsigned int count = as_arch_table_count64();
	int status = -12;

	if (count == 0 || count > AS_TABLES_MAX64) { return -22; }
	for (unsigned int i = 0; i < count; i++) {
		uintptr_t alias = memman64_alloc_4k(&memman64, USER_PAGE_SIZE64);

		if (alias == 0) { goto failed; }
		space->tables.page[i] = alias;
		if (!pool_span64(as_arch_physical64(alias), USER_PAGE_SIZE64) ||
			as_arch_alias64(as_arch_physical64(alias)) != alias) {
			status = -22;
			goto failed;
		}
		memset((void *) alias, 0, USER_PAGE_SIZE64);
	}
	status = as_arch_build64(&space->tables);
	if (status == 0) { return 0; }
failed:
	/* Preserve the original failure; the retained handle exposes failed unwind. */
	(void) tables_free64(space);
	return status;
}

int address_space_init64(void)
{
	uint64_t irq = platform_irq_save64();
	int status;

	if (kernel_space64.state == AS_READY64) {
		platform_irq_restore64(irq);
		return 0;
	}
	if (kernel_space64.state == AS_BUSY64) {
		platform_irq_restore64(irq);
		return -16;
	}
	kernel_space64.state = AS_BUSY64;
	platform_irq_restore64(irq);
	status = tables_free64(&kernel_space64);
	if (status == 0) { status = as_arch_supported64(); }
	if (status == 0) { status = tables_create64(&kernel_space64); }
	state_set64(&kernel_space64, status == 0 ? AS_READY64 : AS_REAP64);
	return status;
}

int address_space_create64(struct ADDRESS_SPACE64 **result)
{
	struct ADDRESS_SPACE64 *space = NULL;
	uint64_t irq;
	int status;

	if (result == NULL || *result != NULL) { return -22; }
	status = address_space_init64();
	if (status != 0) { return status; }
	irq = platform_irq_save64();
	for (unsigned int i = 0; i < USER_SPACE_LIMIT64; i++) {
		if (spaces64[i].state != AS_FREE64) { continue; }
		space = &spaces64[i];
		space->state = AS_BUSY64;
		break;
	}
	platform_irq_restore64(irq);
	if (space == NULL) { return -12; }
	*result = space;
	status = tables_create64(space);
	if (status == 0) { state_set64(space, AS_READY64); return 0; }
	/* tables_create already attempted unwind once; do not spin on a failed free. */
	if (space->tables.page[0] == 0) {
		*result = NULL;
		state_set64(space, AS_FREE64);
	} else { state_set64(space, AS_REAP64); }
	return status;
}

int address_space_destroy64(struct ADDRESS_SPACE64 **result)
{
	struct ADDRESS_SPACE64 *space;
	uint64_t irq;
	int status;

	if (result == NULL) { return -22; }
	space = *result;
	if (space == NULL) { return 0; }
	if (!owned_space64(space)) { return -22; }
	irq = platform_irq_save64();
	if (active_space64 == space || space->state == AS_BUSY64 || space->pins != 0) {
		platform_irq_restore64(irq);
		return -16;
	}
	if (space->state != AS_READY64 && space->state != AS_REAP64) {
		platform_irq_restore64(irq);
		return -22;
	}
	space->state = AS_BUSY64;
	platform_irq_restore64(irq);
	status = tables_free64(space);
	/* A failed table free retains every mapping reference. No backing may
	 * disappear while even a detached page table still refers to it.
	 */
	if (status == 0) {
		while (space->vma_count != 0) {
			struct USER_VMA64 *vma = &space->vmas[space->vma_count - 1];

			if (vma->backing != NULL) {
				status = user_backing_unpin64(vma->backing);
				if (status != 0) { break; }
			}
			memset(vma, 0, sizeof(*vma));
			space->vma_count--;
		}
	}
	if (status == 0) { status = address_space_reclaim64(); }
	if (status == 0) { space->serial = 0; }
	if (status == 0) { *result = NULL; }
	state_set64(space, status == 0 ? AS_FREE64 : AS_REAP64);
	return status;
}

int address_space_pin64(struct ADDRESS_SPACE64 *space)
{
	uint64_t irq = platform_irq_save64();
	int status = 0;

	if (!owned_space64(space)) { status = -22; }
	else if (space->state != AS_READY64) { status = -16; }
	else if (space->pins == UINT32_MAX) { status = -75; }
	else { space->pins++; }
	platform_irq_restore64(irq);
	return status;
}

int address_space_unpin64(struct ADDRESS_SPACE64 *space)
{
	uint64_t irq = platform_irq_save64();
	int status = 0;

	if (!owned_space64(space) || space->pins == 0) { status = -22; }
	else { space->pins--; }
	platform_irq_restore64(irq);
	return status;
}

uint64_t address_space_serial64(const struct ADDRESS_SPACE64 *space)
{
	return space->serial;
}

static int map_region64(struct ADDRESS_SPACE64 *space, uintptr_t address,
	uintptr_t physical, size_t size, unsigned int permissions,
	struct USER_BACKING64 *backing, size_t backing_offset)
{
	uint64_t irq;
	int status = 0;
	struct USER_VMA64 *merge = NULL;

	if (!owned_space64(space) || !page_span64(address, size) ||
		!user_span64(address, size) || !pool_span64(physical, size) ||
		(permissions != USER_READ64 && permissions != (USER_READ64 | USER_WRITE64) &&
		permissions != (USER_READ64 | USER_EXEC64)) ||
		((permissions & USER_EXEC64) && address >= USER_IMAGE_END64)) { return -22; }
	irq = platform_irq_save64();
	if (space->state != AS_READY64 || active_space64 == space || space->pins != 0) {
		platform_irq_restore64(irq);
		return -16;
	}
	space->state = AS_BUSY64;
	platform_irq_restore64(irq);
	for (unsigned int i = 0; i < space->vma_count; i++) {
		struct USER_VMA64 *vma = &space->vmas[i];

		if (physical < vma->physical + vma->size && vma->physical < physical + size &&
			((permissions | vma->permissions) & (USER_WRITE64 | USER_EXEC64)) ==
			(USER_WRITE64 | USER_EXEC64)) {
			state_set64(space, AS_READY64);
			return -22;
		}
		if (vma->address + vma->size == address && vma->physical + vma->size == physical &&
			vma->backing == backing && vma->permissions == permissions &&
			(backing == NULL || vma->offset + vma->size == backing_offset) &&
			vma->size <= SIZE_MAX - size &&
			user_span64(vma->address, vma->size + size)) { merge = vma; }
	}
	if (merge == NULL && space->vma_count == USER_VMA_LIMIT64) {
		state_set64(space, AS_READY64);
		return -12;
	}
	for (size_t offset = 0; offset < size; offset += USER_PAGE_SIZE64) {
		uint64_t *leaf = as_arch_leaf64(&space->tables, address + offset);

		if (leaf == NULL) { status = -22; break; }
		if (*leaf != 0) { status = -17; break; }
	}
	if (status == 0) {
		for (size_t offset = 0; offset < size; offset += USER_PAGE_SIZE64) {
			uint64_t *leaf = as_arch_leaf64(&space->tables, address + offset);

			*leaf = as_arch_encode64(physical + offset, permissions);
		}
		if (merge != NULL) {
			merge->size += size;
			/* The coalesced VMA already holds its one mapping reference. */
			if (backing != NULL) { (void) user_backing_unpin64(backing); }
		} else {
			space->vmas[space->vma_count++] = (struct USER_VMA64) {
				.address = address, .physical = physical, .size = size,
				.offset = backing_offset, .permissions = permissions, .backing = backing
			};
		}
	}
	state_set64(space, AS_READY64);
	return status;
}

int address_space_map64(struct ADDRESS_SPACE64 *space, uintptr_t address,
	uintptr_t physical, size_t size, unsigned int permissions)
{
	return map_region64(space, address, physical, size, permissions, NULL, 0);
}

int address_space_map_backing64(struct ADDRESS_SPACE64 *space, uintptr_t address,
	struct USER_BACKING64 *backing, size_t offset, size_t size, unsigned int permissions)
{
	int status = user_backing_pin64(backing);

	if (status != 0) { return status; }
	if (offset >= backing->size || size > backing->size - offset) { status = -22; }
	else {
		status = map_region64(space, address, backing->physical + offset,
			size, permissions, backing, offset);
	}
	if (status != 0) { (void) user_backing_unpin64(backing); }
	return status;
}

/* Caller holds irq-save, so the VMA list and tables cannot change. */
static int query_page64(const struct ADDRESS_SPACE64 *space, uintptr_t address,
	struct USER_PAGE64 *page)
{
	uint64_t *leaf;
	struct USER_PAGE64 found;
	int status;

	if (!owned_space64(space) || page == NULL) { return -22; }
	if (space->state != AS_READY64) { return -16; }
	if (!user_span64(address, 1)) { return -14; }
	leaf = as_arch_leaf64(&space->tables, address);
	if (leaf == NULL) { return -14; }
	status = as_arch_decode64(*leaf, &found.physical, &found.permissions);
	if (status != 0 || !pool_span64(found.physical, USER_PAGE_SIZE64)) { return -14; }
	found.physical += address & (USER_PAGE_SIZE64 - 1);
	found.kernel_address = as_arch_alias64(found.physical);
	found.born = 0;
	for (unsigned int i = 0; i < space->vma_count; i++) {
		const struct USER_VMA64 *vma = &space->vmas[i];

		if (address < vma->address || address - vma->address >= vma->size) { continue; }
		if (found.physical != vma->physical + address - vma->address ||
			found.permissions != vma->permissions) { return -14; }
		found.born = vma->born;
		*page = found;
		return 0;
	}
	return -14;
}

int address_space_query64(const struct ADDRESS_SPACE64 *space, uintptr_t address,
	struct USER_PAGE64 *page)
{
	uint64_t irq = platform_irq_save64();
	int status = query_page64(space, address, page);

	platform_irq_restore64(irq);
	return status;
}

int address_space_validate64(const struct ADDRESS_SPACE64 *space, uintptr_t address,
	size_t size, unsigned int access)
{
	uintptr_t end;
	struct ADDRESS_SPACE64 *owner = (struct ADDRESS_SPACE64 *) space;
	int status;

	if (size == 0 || access == 0 || (access & ~7U) != 0) { return -22; }
	if (!user_span64(address, size)) { return -14; }
	status = address_space_pin64(owner);
	if (status != 0) { return status; }
	end = address + size;
	while (address < end) {
		struct USER_PAGE64 page;

		status = address_space_query64(space, address, &page);

		if (status != 0) { break; }
		if ((page.permissions & access) != access) { status = -14; break; }
		address = (address & ~(uintptr_t) (USER_PAGE_SIZE64 - 1)) + USER_PAGE_SIZE64;
	}
	(void) address_space_unpin64(owner);
	return status;
}

int address_space_activate64(struct ADDRESS_SPACE64 *space)
{
	if (!as_arch_irq_off64()) { return -1; }
	if (space == NULL) { space = &kernel_space64; }
	else if (!owned_space64(space)) { return -22; }
	if (space->state != AS_READY64) { return -16; }
	as_arch_install64(as_arch_physical64(space->tables.page[0]));
	active_space64 = space;
	return 0;
}

int address_space_replace64(struct ADDRESS_SPACE64 *old, struct ADDRESS_SPACE64 *next)
{
	if (!as_arch_irq_off64() || !owned_space64(old) || !owned_space64(next) ||
		old == next || active_space64 != old) { return -22; }
	if (old->state != AS_READY64 || next->state != AS_READY64 ||
		old->pins != 0 || next->pins != 0) { return -16; }
	return address_space_activate64(next);
}

int user_backing_alloc64(struct USER_BACKING64 *backing, size_t size)
{
	uintptr_t alias;
	uint64_t irq;

	if (backing == NULL || !page_span64(0, size) ||
		size > MEMMAN64_EARLY_END - MEMMAN64_EARLY_START) { return -22; }
	irq = platform_irq_save64();
	if (backing->kernel_address != 0 || backing->physical != 0 ||
		backing->size != 0 || backing->pins != 0 || backing->busy) {
		platform_irq_restore64(irq);
		return -22;
	}
	backing->busy = 1;
	platform_irq_restore64(irq);
	alias = memman64_alloc_4k(&memman64, size);
	if (alias == 0) {
		irq = platform_irq_save64();
		backing->busy = 0;
		platform_irq_restore64(irq);
		return -12;
	}
	backing->kernel_address = alias;
	backing->physical = as_arch_physical64(alias);
	backing->size = size;
	if (!pool_span64(backing->physical, size) ||
		as_arch_alias64(backing->physical) != alias) {
		/* Keep ownership even when an invalid allocator result cannot be freed. */
		int status = memman64_free_4k(&memman64, alias, size);

		irq = platform_irq_save64();
		if (status == 0) { memset(backing, 0, sizeof(*backing)); }
		backing->busy = 0;
		platform_irq_restore64(irq);
		return -22;
	}
	memset((void *) alias, 0, size);
	irq = platform_irq_save64();
	backing->busy = 0;
	platform_irq_restore64(irq);
	return 0;
}

static int backing_valid64(const struct USER_BACKING64 *backing)
{
	return pool_span64(backing->physical, backing->size) &&
		backing->kernel_address == as_arch_alias64(backing->physical);
}

int user_backing_pin64(struct USER_BACKING64 *backing)
{
	uint64_t irq = platform_irq_save64();
	int status = 0;

	if (backing == NULL) { status = -22; }
	else if (backing->busy) { status = -16; }
	else if (!backing_valid64(backing)) { status = -22; }
	else if (backing->pins == UINT32_MAX) { status = -75; }
	else { backing->pins++; }
	platform_irq_restore64(irq);
	return status;
}

int user_backing_unpin64(struct USER_BACKING64 *backing)
{
	uint64_t irq = platform_irq_save64();
	int status = 0;

	if (backing == NULL || backing->pins == 0 || backing->busy) { status = -22; }
	else { backing->pins--; }
	platform_irq_restore64(irq);
	return status;
}

int user_backing_free64(struct USER_BACKING64 *backing)
{
	int status;
	uint64_t irq;

	if (backing == NULL) { return -22; }
	irq = platform_irq_save64();
	if (backing->busy || backing->pins != 0) {
		platform_irq_restore64(irq);
		return -16;
	}
	if (backing->kernel_address == 0 && backing->physical == 0 && backing->size == 0) {
		platform_irq_restore64(irq);
		return 0;
	}
	if (!backing_valid64(backing)) {
		platform_irq_restore64(irq);
		return -22;
	}
	backing->busy = 1;
	platform_irq_restore64(irq);
	status = memman64_free_4k(&memman64, backing->kernel_address, backing->size);
	irq = platform_irq_save64();
	if (status == 0) { memset(backing, 0, sizeof(*backing)); }
	else { backing->busy = 0; }
	platform_irq_restore64(irq);
	return status;
}

int user_backing_sync_code64(const struct USER_BACKING64 *backing,
	size_t offset, size_t size)
{
	if (backing == NULL || !pool_span64(backing->physical, backing->size) ||
		backing->kernel_address != as_arch_alias64(backing->physical) || size == 0 ||
		offset >= backing->size || size > backing->size - offset) { return -22; }
	return as_arch_sync_code64(backing->kernel_address + offset, size);
}

int address_space_clone64(struct ADDRESS_SPACE64 *source, struct ADDRESS_SPACE64 **result)
{
	/* At most one allocation per distinct backing, retaining alias relations. */
	struct USER_BACKING64 *originals[USER_VMA_LIMIT64];
	struct USER_BACKING64 *copies[USER_VMA_LIMIT64];
	unsigned int count = 0;
	struct ADDRESS_SPACE64 *child = NULL;
	int status;

	if (result == NULL || *result != NULL || as_arch_irq_off64()) { return -22; }
	status = address_space_pin64(source);
	if (status != 0) { return status; }
	/* Reject borrowed mappings before allocating. Every real process VMA
	 * holds a backing reference; physical addresses alone are not ownership.
	 */
	for (unsigned int i = 0; i < source->vma_count; i++) {
		const struct USER_VMA64 *vma = &source->vmas[i];

		if (vma->backing == NULL) { status = -95; goto out; }
		if (vma->permissions == 0) { continue; }
		status = address_space_validate64(source, vma->address, vma->size, vma->permissions);
		if (status != 0) { goto out; }
	}
	status = address_space_create64(&child);
	if (status != 0) { goto out; }
	/* The destination handle stays private until the complete clone returns. */
	for (unsigned int i = 0; i < source->vma_count && status == 0; i++) {
		const struct USER_VMA64 *vma = &source->vmas[i];
		struct USER_BACKING64 *backing = vma->backing;
		unsigned int index;

		for (index = 0; index < count && originals[index] != backing; index++) { }
		if (!vma->shared) {
			if (index == count) {
				status = address_space_backing64(backing->size, &copies[index]);
				if (status != 0) { break; }
				originals[count++] = backing;
				/* No IRQ-off guard or source mutation around the potentially
				 * large copy. Mapping refs + the source pin keep aliases valid.
				 */
				memcpy((void *) copies[index]->kernel_address,
					(const void *) backing->kernel_address, backing->size);
			}
			backing = copies[index];
		}
		if (vma->permissions & USER_EXEC64) {
			status = user_backing_sync_code64(backing, vma->offset, vma->size);
			if (status != 0) { break; }
		}
		status = window_span64(vma->address, vma->size) ?
			address_space_place64(child, vma->address, backing, vma->offset, vma->size,
				vma->permissions, USER_MAP_FIXED64 | (vma->shared ? USER_MAP_SHARED64 : 0) |
				(vma->read_only ? USER_MAP_READ_ONLY64 : 0), NULL) :
			address_space_map_backing64(child, vma->address, backing,
				vma->offset, vma->size, vma->permissions);
	}
	while (count != 0) { (void) user_backing_unpin64(copies[--count]); }
	/* Destroy first revokes tables, then mapping pins, then their backing.
	 * A failed free retains an unusable handle for the caller's next retry.
	 */
	if (status != 0) {
		(void) address_space_destroy64(&child);
		(void) address_space_reclaim64();
	}
out:
	(void) address_space_unpin64(source);
	*result = child;
	return status;
}

int address_space_backing64(size_t size, struct USER_BACKING64 **result)
{
	struct MAP_BACKING64 *found = NULL;
	uint64_t total = 0, irq = platform_irq_save64();
	int status = -12;

	*result = NULL;
	for (unsigned int i = 0; i < MAP_BACKINGS64; i++) {
		if (backings64[i].state != BACKING_FREE64) { total += backings64[i].backing.size; }
		else if (found == NULL) { found = &backings64[i]; }
	}
	if (size > MAP_TOTAL64 || total > MAP_TOTAL64 - size) { found = NULL; }
	if (found != NULL) { found->state = BACKING_BUSY64; }
	platform_irq_restore64(irq);
	if (found == NULL) { return status; }
	status = user_backing_alloc64(&found->backing, size);
	irq = platform_irq_save64();
	if (status == 0) {
		(void) user_backing_pin64(&found->backing);
		*result = &found->backing;
	}
	/* An allocation that could not be undone stays for reclaim. */
	found->state = found->backing.size != 0 ? BACKING_READY64 : BACKING_FREE64;
	platform_irq_restore64(irq);
	return status;
}

int address_space_reclaim64(void)
{
	int status = 0;

	for (unsigned int i = 0; i < MAP_BACKINGS64 && status == 0; i++) {
		struct MAP_BACKING64 *slot = &backings64[i];
		uint64_t irq = platform_irq_save64();
		int idle = slot->state == BACKING_READY64 && slot->backing.pins == 0;

		if (idle) { slot->state = BACKING_BUSY64; }
		platform_irq_restore64(irq);
		if (!idle) { continue; }
		status = user_backing_free64(&slot->backing);
		irq = platform_irq_save64();
		slot->state = status == 0 ? BACKING_FREE64 : BACKING_READY64;
		platform_irq_restore64(irq);
	}
	return status;
}

/* Caller holds irq-save for this and the next three. */
static void entries_set64(struct ADDRESS_SPACE64 *space, const struct USER_VMA64 *vma)
{
	for (size_t offset = 0; offset < vma->size; offset += USER_PAGE_SIZE64) {
		*as_arch_leaf64(&space->tables, vma->address + offset) = vma->permissions == 0 ? 0 :
			as_arch_encode64(vma->physical + offset, vma->permissions);
	}
}

/* Another root's stale translations go when it is installed. */
static void entries_publish64(struct ADDRESS_SPACE64 *space)
{
	if (active_space64 == space) {
		as_arch_install64(as_arch_physical64(space->tables.page[0]));
	}
}

/* Mappings that begin before and end after `address`: none or one. */
static struct USER_VMA64 *vma_across64(struct ADDRESS_SPACE64 *space, uintptr_t address)
{
	for (unsigned int i = 0; i < space->vma_count; i++) {
		struct USER_VMA64 *vma = &space->vmas[i];

		if (address > vma->address && address - vma->address < vma->size) { return vma; }
	}
	return NULL;
}

/* Let a mapping begin at `address`. There is a free entry if that is needed. */
static void vma_split64(struct ADDRESS_SPACE64 *space, uintptr_t address)
{
	struct USER_VMA64 *vma = vma_across64(space, address), *rest;
	size_t head;

	if (vma == NULL) { return; }
	head = address - vma->address;
	rest = &space->vmas[space->vma_count++];
	*rest = *vma;
	rest->address += head;
	rest->physical += head;
	rest->offset += head;
	rest->size -= head;
	vma->size = head;
	(void) user_backing_pin64(rest->backing);
}

static void range_clear64(struct ADDRESS_SPACE64 *space, uintptr_t address, size_t size)
{
	vma_split64(space, address);
	vma_split64(space, address + size);
	for (unsigned int i = 0; i < space->vma_count;) {
		struct USER_VMA64 *vma = &space->vmas[i];

		if (vma->address < address || vma->address - address >= size) { i++; continue; }
		vma->permissions = 0;
		entries_set64(space, vma);
		(void) user_backing_unpin64(vma->backing);
		*vma = space->vmas[--space->vma_count];
		memset(&space->vmas[space->vma_count], 0, sizeof(*vma));
	}
}

static int splits64(struct ADDRESS_SPACE64 *space, uintptr_t address, size_t size)
{
	return (vma_across64(space, address) != NULL) + (vma_across64(space, address + size) != NULL);
}

static int window_ready64(const struct ADDRESS_SPACE64 *space, uintptr_t address, size_t size)
{
	return owned_space64(space) && space->state == AS_READY64 && page_span64(address, size) &&
		window_span64(address, size);
}

static int permissions_valid64(unsigned int permissions, int shared)
{
	return permissions == 0 || permissions == USER_READ64 ||
		permissions == (USER_READ64 | USER_WRITE64) ||
		(permissions == (USER_READ64 | USER_EXEC64) && !shared);
}

/* First fit; O(n^2) with at most 256 mappings. */
static uintptr_t window_find64(const struct ADDRESS_SPACE64 *space, uintptr_t address,
	size_t size)
{
	int moved;

	do {
		moved = 0;
		if (!window_span64(address, size)) { return 0; }
		for (unsigned int i = 0; i < space->vma_count; i++) {
			const struct USER_VMA64 *vma = &space->vmas[i];

			if (address < vma->address + vma->size && vma->address < address + size) {
				address = vma->address + vma->size;
				moved = 1;
			}
		}
	} while (moved);
	return address;
}

/* Backing behind the window, each once however many mappings it has. */
static size_t window_backing64(const struct ADDRESS_SPACE64 *space)
{
	size_t total = 0;

	for (unsigned int i = 0; i < space->vma_count; i++) {
		unsigned int j = 0;

		if (!window_span64(space->vmas[i].address, 1)) { continue; }
		while (space->vmas[j].backing != space->vmas[i].backing) { j++; }
		if (j == i) { total += space->vmas[i].backing->size; }
	}
	return total;
}

static int window_tables64(struct ADDRESS_SPACE64 *space, uintptr_t address, size_t size)
{
	unsigned int slot = AS_TABLES_EAGER64 + (unsigned int) ((address - UNIX_MAP_BASE64) >> 21);
	unsigned int last = AS_TABLES_EAGER64 +
		(unsigned int) ((address + size - 1 - UNIX_MAP_BASE64) >> 21);

	for (; slot <= last; slot++) {
		uintptr_t alias;

		if (space->tables.page[slot] != 0) { continue; }
		alias = memman64_alloc_4k(&memman64, USER_PAGE_SIZE64);
		if (alias == 0) { return -12; }
		memset((void *) alias, 0, USER_PAGE_SIZE64);
		space->tables.page[slot] = alias;
		as_arch_link64(&space->tables, slot);
	}
	return 0;
}

int address_space_place64(struct ADDRESS_SPACE64 *space, uintptr_t address,
	struct USER_BACKING64 *backing, size_t offset, size_t size,
	unsigned int permissions, unsigned int flags, uintptr_t *result)
{
	int shared = (flags & USER_MAP_SHARED64) != 0;
	uint64_t irq;
	int status;

	if (!page_span64(offset, size) || offset >= backing->size || size > backing->size - offset ||
		!permissions_valid64(permissions, shared)) { return -22; }
	if (!(flags & USER_MAP_FIXED64)) {
		uintptr_t found = page_span64(address, size) && address >= UNIX_MAP_BASE64 ?
			window_find64(space, address, size) : 0;

		address = found != 0 ? found : window_find64(space, UNIX_MAP_BASE64, size);
		if (address == 0) { return -12; }
	}
	if (!window_ready64(space, address, size)) { return -22; }
	if (window_backing64(space) + (backing->pins == 1 ? backing->size : 0) > MAP_SPACE64) {
		return -12;
	}
	status = window_tables64(space, address, size);
	if (status == 0) { status = user_backing_pin64(backing); }
	if (status != 0) { return status; }
	irq = platform_irq_save64();
	if (space->vma_count + (unsigned int) splits64(space, address, size) >= USER_VMA_LIMIT64) {
		(void) user_backing_unpin64(backing);
		platform_irq_restore64(irq);
		return -12;
	}
	range_clear64(space, address, size);
	struct USER_VMA64 *vma = &space->vmas[space->vma_count++];

	*vma = (struct USER_VMA64) {
		.address = address, .physical = backing->physical + offset, .size = size,
		.offset = offset, .permissions = permissions, .shared = shared,
		.read_only = (flags & USER_MAP_READ_ONLY64) != 0,
		.born = ++space->serial, .backing = backing
	};
	entries_set64(space, vma);
	entries_publish64(space);
	platform_irq_restore64(irq);
	if (result != NULL) { *result = address; }
	return 0;
}

int address_space_unmap64(struct ADDRESS_SPACE64 *space, uintptr_t address, size_t size)
{
	uint64_t irq;
	int status = 0;

	if (!window_ready64(space, address, size)) { return -22; }
	irq = platform_irq_save64();
	/* Splitting comes first, so at the limit only whole mappings can go. */
	if (space->vma_count + (unsigned int) splits64(space, address, size) > USER_VMA_LIMIT64) {
		status = -12;
	} else {
		range_clear64(space, address, size);
		entries_publish64(space);
	}
	platform_irq_restore64(irq);
	return status;
}

int address_space_shared64(struct ADDRESS_SPACE64 *space, uintptr_t address,
	struct USER_BACKING64 **backing, size_t *offset, size_t *size)
{
	uint64_t irq = platform_irq_save64();
	int status = -12;

	for (unsigned int i = 0; i < space->vma_count; i++) {
		const struct USER_VMA64 *vma = &space->vmas[i];

		if (address < vma->address || address - vma->address >= vma->size) { continue; }
		*backing = vma->shared ? vma->backing : NULL;
		*offset = vma->offset + address - vma->address;
		*size = vma->size - (address - vma->address);
		status = 0;
	}
	platform_irq_restore64(irq);
	return status;
}

int address_space_protect64(struct ADDRESS_SPACE64 *space, uintptr_t address,
	size_t size, unsigned int permissions)
{
	size_t covered = 0;
	uint64_t irq;

	if (!window_ready64(space, address, size)) { return -22; }
	for (unsigned int i = 0; i < space->vma_count; i++) {
		const struct USER_VMA64 *vma = &space->vmas[i];
		uintptr_t from = vma->address > address ? vma->address : address;
		uintptr_t to = vma->address + vma->size < address + size ?
			vma->address + vma->size : address + size;

		if (from >= to) { continue; }
		covered += to - from;
		if (!permissions_valid64(permissions, vma->shared)) { return -22; }
		if (vma->read_only && (permissions & USER_WRITE64)) { return -13; }
		if (permissions & USER_EXEC64) {
			int status = user_backing_sync_code64(vma->backing,
				vma->offset + from - vma->address, to - from);

			if (status != 0) { return status; }
		}
	}
	if (covered != size) { return -12; }
	irq = platform_irq_save64();
	if (space->vma_count + (unsigned int) splits64(space, address, size) > USER_VMA_LIMIT64) {
		platform_irq_restore64(irq);
		return -12;
	}
	vma_split64(space, address);
	vma_split64(space, address + size);
	for (unsigned int i = 0; i < space->vma_count; i++) {
		struct USER_VMA64 *vma = &space->vmas[i];

		if (vma->address < address || vma->address - address >= size) { continue; }
		vma->permissions = permissions;
		entries_set64(space, vma);
	}
	entries_publish64(space);
	platform_irq_restore64(irq);
	return 0;
}
