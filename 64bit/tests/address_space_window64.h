#ifndef MOWKOW64_ADDRESS_SPACE_WINDOW64_H
#define MOWKOW64_ADDRESS_SPACE_WINDOW64_H

#define MAP64 UNIX_MAP_BASE64
#define PAGES64(count) ((size_t) (count) * 4096)

/* Zeroed private or shared pages, at `address` when that is not 0. */
static int map64(struct ADDRESS_SPACE64 *space, uintptr_t address, size_t pages,
	unsigned int permissions, unsigned int flags, uintptr_t *place)
{
	struct USER_BACKING64 *backing = NULL;
	int status = address_space_backing64(PAGES64(pages), &backing);

	if (status != 0) { assert(backing == NULL); return status; }
	assert(backing->pins == 1 && ((unsigned char *) backing->kernel_address)[0] == 0);
	status = address_space_place64(space, address, backing, 0, PAGES64(pages), permissions,
		flags | (address != 0 ? USER_MAP_FIXED64 : 0), place);
	assert(user_backing_unpin64(backing) == 0);
	assert(address_space_reclaim64() == 0 && !irq_off64);
	return status;
}

static unsigned char *byte64(const struct ADDRESS_SPACE64 *space, uintptr_t address,
	unsigned int permissions)
{
	uintptr_t pa = 0;
	unsigned int flags = 0;

	if (walk64(space, address, &pa, &flags) != 0) { flags = 0; }
	if (flags != permissions) { return NULL; }
	return permissions == 0 ? (unsigned char *) "" : (unsigned char *) as_cpu_alias64(pa);
}

static void window_changes64(void)
{
	struct ADDRESS_SPACE64 *space = NULL;
	struct USER_BACKING64 *backing = NULL;
	struct USER_PAGE64 page;
	uintptr_t first = 0, second = 0, third = 0;
	uint64_t serial;
	size_t empty, tables;
	unsigned int events;

	reset64(); assert(address_space_create64(&space) == 0);
	empty = live_pages64;
	assert(map64(space, 0, 4, 3, 0, &first) == 0 && first == MAP64);
	tables = live_pages64 - 4 - empty;
	assert(tables == 1 && space->vma_count == 1);
	assert(map64(space, 0, 2, 0, 0, &second) == 0 && second == MAP64 + PAGES64(4));
	assert(byte64(space, second, 0) && address_space_validate64(space, second, 1, 1) == -14);
	assert(address_space_validate64(space, first, PAGES64(4), 3) == 0);
	assert(address_space_validate64(space, first, PAGES64(5), 1) == -14);

	/* The live root is published anew, as one step. */
	irq_off64 = 1; assert(address_space_activate64(space) == 0); irq_off64 = 0;
	events = event_count64;
	memset(byte64(space, first + PAGES64(1), 3), 0x41, 4096);
	serial = address_space_serial64(space);
	assert(address_space_unmap64(space, first + PAGES64(1), PAGES64(1)) == 0);
	assert(event_count64 > events && !irq_off64);
	assert(byte64(space, first, 3) && byte64(space, first + PAGES64(1), 0));
	assert(byte64(space, first + PAGES64(2), 3) && space->vma_count == 3);
	/* The rest keeps the backing and is not newer than it was. */
	assert(address_space_reclaim64() == 0 && live_pages64 == empty + tables + 6);
	assert(address_space_query64(space, first + PAGES64(2), &page) == 0 && page.born <= serial);
	events = event_count64;
	/* The hole is found again; what lands there is new and clear. */
	assert(map64(space, 0, 1, 3, 0, &third) == 0 && third == first + PAGES64(1));
	assert(byte64(space, third, 3)[0] == 0);
	assert(address_space_query64(space, third, &page) == 0 && page.born > serial);
	assert(event_count64 > events);

	/* Protection splits, applies and reports holes without a change. */
	assert(address_space_protect64(space, first + PAGES64(2), PAGES64(1), 1) == 0);
	assert(byte64(space, first + PAGES64(2), 1) && byte64(space, first + PAGES64(3), 3));
	assert(address_space_protect64(space, first, PAGES64(3), 5) == 0);
	assert(byte64(space, first, 5) && byte64(space, third, 5));
	assert(address_space_protect64(space, first, PAGES64(7), 3) == -12);
	assert(byte64(space, first, 5) && byte64(space, second, 0));
	assert(address_space_protect64(space, second, PAGES64(2), 3) == 0);
	assert(byte64(space, second + PAGES64(1), 3)[0] == 0);
	assert(address_space_protect64(space, first, PAGES64(1), 7) == -22);
	assert(address_space_protect64(space, 0x400000, 4096, 1) == -22);
	assert(address_space_unmap64(space, 0x400000, 4096) == -22);
	assert(address_space_unmap64(space, first + 1, 4096) == -22);
	assert(address_space_unmap64(space, UNIX_MAP_END64 - 4096, 8192) == -22);
	assert(address_space_unmap64(space, UNIX_MAP_END64 - 4096, 4096) == 0);

	/* FIXED replaces across mappings; a refusal keeps what was there. */
	memset(byte64(space, second, 3), 0x42, 4096);
	assert(map64(space, first + PAGES64(3), 2, 1, 0, &third) == 0);
	assert(third == first + PAGES64(3) && byte64(space, third, 1)[0] == 0);
	assert(byte64(space, second, 1)[0] == 0 && byte64(space, second + PAGES64(1), 3));
	assert(map64(space, 0x400000, 1, 3, 0, NULL) == -22);
	assert(map64(space, UNIX_MAP_END64 - 4096, 2, 3, 0, NULL) == -22);
	alloc_fail64 = (int) alloc_calls64 + 1;
	assert(map64(space, UNIX_MAP_END64 - 4096, 1, 3, 0, NULL) == -12);
	alloc_fail64 = (int) alloc_calls64;
	assert(map64(space, second, 1, 3, 0, NULL) == -12);
	alloc_fail64 = -1;
	assert(byte64(space, second, 1));
	assert(address_space_unmap64(space, MAP64, UNIX_MAP_END64 - MAP64) == 0);
	assert(space->vma_count == 0 && address_space_reclaim64() == 0);
	assert(live_pages64 == empty + tables);

	/* A hint is taken where it fits, otherwise the search starts over. */
	assert(address_space_backing64(PAGES64(1), &backing) == 0);
	assert(address_space_place64(space, UNIX_MAP_END64 - 4096, backing, 0, 4096, 3, 0,
		&first) == 0 && first == UNIX_MAP_END64 - 4096);
	assert(address_space_place64(space, UNIX_MAP_END64 - 4096, backing, 0, 4096, 1, 0,
		&first) == 0 && first == MAP64);
	assert(address_space_place64(space, 0, backing, 4096, 4096, 3, 0, &first) == -22);
	assert(address_space_place64(space, 0, backing, 0, 8192, 3, 0, &first) == -22);
	assert(address_space_place64(space, 0, backing, 0, 4096, 2, 0, &first) == -22);
	assert(address_space_place64(space, 0, backing, 0, 4096, 5, USER_MAP_SHARED64, &first) == -22);
	assert(backing->pins == 3 && user_backing_unpin64(backing) == 0);
	/* Memory goes with its last mapping; a failed free is tried again. */
	assert(address_space_unmap64(space, MAP64, 4096) == 0 && address_space_reclaim64() == 0);
	assert(live_pages64 == empty + tables + 2);
	assert(address_space_unmap64(space, UNIX_MAP_END64 - 4096, 4096) == 0);
	free_fail64 = (int) free_calls64;
	assert(address_space_reclaim64() == -12 && live_pages64 == empty + tables + 2);
	free_fail64 = -1;
	assert(address_space_reclaim64() == 0 && live_pages64 == empty + tables + 1);
	irq_off64 = 1; assert(address_space_activate64(NULL) == 0); irq_off64 = 0;
	assert(address_space_destroy64(&space) == 0 && live_pages64 == empty - as_arch_table_count64());
}

static void window_limits64(void)
{
	struct ADDRESS_SPACE64 *space = NULL;
	struct USER_BACKING64 *backing = NULL;
	uintptr_t place = 0;
	size_t base;

	reset64(); assert(address_space_create64(&space) == 0);
	/* Two halves of 32 MiB, then nothing more; FIXED does not count twice. */
	assert(map64(space, 0, 8192, 3, 0, &place) == 0);
	assert(map64(space, 0, 8191, 3, 0, &place) == 0);
	assert(map64(space, 0, 2, 3, 0, &place) == -12);
	assert(map64(space, 0, 1, 3, 0, &place) == 0);
	assert(address_space_unmap64(space, MAP64, UNIX_MAP_END64 - MAP64) == 0);
	assert(address_space_reclaim64() == 0);
	/* Backing that is mapped twice counts once. */
	assert(address_space_backing64(PAGES64(8192), &backing) == 0);
	assert(address_space_place64(space, 0, backing, 0, PAGES64(8192), 3, 0, &place) == 0);
	assert(address_space_place64(space, 0, backing, 0, PAGES64(8192), 3, 0, &place) == 0);
	assert(user_backing_unpin64(backing) == 0);
	assert(map64(space, 0, 8192, 3, 0, &place) == 0 && map64(space, 0, 1, 3, 0, &place) == -12);
	assert(address_space_unmap64(space, MAP64, UNIX_MAP_END64 - MAP64) == 0);
	assert(address_space_reclaim64() == 0);
	base = live_pages64;
	assert(address_space_backing64(MAP_TOTAL64 + 4096, &backing) == -12);
	/* 256 mappings: one more fails, and so does a hole in one. */
	assert(address_space_backing64(PAGES64(3), &backing) == 0);
	for (unsigned int i = 0; i < USER_VMA_LIMIT64; i++) {
		assert(address_space_place64(space, 0, backing, 0, PAGES64(3), 3, 0, &place) == 0);
	}
	assert(address_space_place64(space, 0, backing, 0, 4096, 3, 0, &place) == -12);
	assert(address_space_unmap64(space, MAP64 + 4096, 4096) == -12);
	assert(address_space_protect64(space, MAP64 + 4096, 4096, 1) == -12);
	assert(byte64(space, MAP64 + 4096, 3) && backing->pins == USER_VMA_LIMIT64 + 1);
	assert(address_space_unmap64(space, MAP64, PAGES64(3)) == 0);
	assert(address_space_unmap64(space, MAP64 + PAGES64(3), 4096) == 0);
	assert(user_backing_unpin64(backing) == 0);
	assert(address_space_unmap64(space, MAP64, UNIX_MAP_END64 - MAP64) == 0);
	assert(address_space_reclaim64() == 0 && live_pages64 == base);
	/* No room between mappings is not found by wrapping around. */
	assert(address_space_backing64(PAGES64(1), &backing) == 0);
	for (uintptr_t at = MAP64; at < UNIX_MAP_END64; at += 0x1000000) {
		assert(address_space_place64(space, at, backing, 0, 4096, 1, USER_MAP_FIXED64, NULL) == 0);
	}
	assert(user_backing_unpin64(backing) == 0);
	assert(map64(space, 0, 4096, 3, 0, &place) == -12);
	assert(map64(space, 0, 4095, 3, 0, &place) == 0 && place == MAP64 + 4096);
	assert(address_space_destroy64(&space) == 0 && live_pages64 == as_arch_table_count64());
}

static void window_clone64(void)
{
	struct ADDRESS_SPACE64 *source = NULL, *child = NULL;
	uintptr_t private = 0, shared = 0, none = 0, code = 0;
	size_t base, copied;
	unsigned int allocations;

	reset64(); assert(address_space_create64(&source) == 0);
	assert(map64(source, 0, 2, 3, 0, &private) == 0);
	assert(map64(source, 0, 1, 3, USER_MAP_SHARED64, &shared) == 0);
	assert(map64(source, 0, 1, 0, 0, &none) == 0);
	assert(map64(source, 0, 1, 3, 0, &code) == 0);
	memset(byte64(source, private, 3), 0x51, 4096);
	memset(byte64(source, code, 3), 0x53, 4096);
	assert(address_space_protect64(source, code, 4096, 5) == 0);
	assert(address_space_protect64(source, private + 4096, 4096, 0) == 0);
	base = live_pages64; allocations = alloc_calls64;
	assert(address_space_clone64(source, &child) == 0);
	allocations = alloc_calls64 - allocations; copied = live_pages64 - base;
	assert(copied == as_arch_table_count64() + 1 + 4);
	assert(byte64(child, private, 3) != byte64(source, private, 3));
	assert(byte64(child, private, 3)[4095] == 0x51 && byte64(child, code, 5)[9] == 0x53);
	assert(byte64(child, none, 0) && byte64(child, private + 4096, 0));
	/* Reserved pages come along with what they hold. */
	assert(address_space_protect64(child, private + 4096, 4096, 3) == 0);
	*byte64(child, shared, 3) = 7;
	assert(*byte64(source, shared, 3) == 7);
	/* The shared page outlives whoever leaves first. */
	assert(address_space_destroy64(&source) == 0 && *byte64(child, shared, 3) == 7);
	assert(address_space_clone64(child, &source) == 0);
	assert(address_space_destroy64(&child) == 0 && *byte64(source, shared, 3) == 7);
	assert(live_pages64 == base);
	for (unsigned int i = 0; i < allocations; i++) {
		alloc_fail64 = (int) (alloc_calls64 + i);
		assert(address_space_clone64(source, &child) == -12 && child == NULL);
		alloc_fail64 = -1;
		assert(live_pages64 == base);
	}
	assert(address_space_destroy64(&source) == 0 && live_pages64 == as_arch_table_count64());
}

#endif
