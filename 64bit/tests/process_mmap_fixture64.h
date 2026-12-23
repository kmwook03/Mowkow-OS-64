#ifndef MOWKOW64_PROCESS_MMAP_FIXTURE64_H
#define MOWKOW64_PROCESS_MMAP_FIXTURE64_H

#define ANON64 (UNIX64_MAP_PRIVATE | UNIX64_MAP_ANONYMOUS)
#define RW64 (UNIX64_PROT_READ | UNIX64_PROT_WRITE)

static void mmap_calls64(struct PROCESS64 *process)
{
	const uintptr_t base = UNIX_MAP_BASE64;
	char text[8] = {0};
	size_t live;

	assert(unix_mmap64(process, 0, 0, RW64, ANON64, 0, 0) == -22);
	assert(unix_mmap64(process, 0, 4096, RW64, UNIX64_MAP_ANONYMOUS, 0, 0) == -22);
	assert(unix_mmap64(process, 0, 4096, RW64, ANON64 | UNIX64_MAP_SHARED, 0, 0) == -22);
	assert(unix_mmap64(process, 0, 4096, RW64, ANON64 | 0x100000, 0, 0) == -22);
	assert(unix_mmap64(process, 0, 4096, RW64, UNIX64_MAP_PRIVATE, 99, 0) == -9);
	assert(unix_mmap64(process, 0, 4096, 8, ANON64, 0, 0) == -22);
	assert(unix_mmap64(process, 0, 4096, 7, ANON64, 0, 0) == -95);
	assert(unix_mmap64(process, 0, SIZE_MAX, RW64, ANON64, 0, 0) == -12);
	assert(unix_mmap64(process, 1, 4096, RW64, ANON64 | UNIX64_MAP_FIXED, 0, 0) == -22);
	assert(unix_mmap64(process, 0x400000, 4096, RW64, ANON64 | UNIX64_MAP_FIXED, 0, 0) == -22);
	live = live_pages64;
	/* Sizes round up, hints down; write alone can be read too. */
	assert(unix_mmap64(process, base + 5, 4097, UNIX64_PROT_WRITE, ANON64, 0, 0) == (int64_t) base);
	assert(process64_user_write_valid((void *) base, 8192));
	assert(!process64_user_range_valid((void *) base, 8193));
	assert(copy_to_user64((void *) (base + 4094), "abcd", 4) == 0);
	assert(copy_from_user64(text, (void *) (base + 4094), 4) == 0 && memcmp(text, "abcd", 4) == 0);
	assert(copy_string_from_user64(text, sizeof(text), (void *) (base + 4094)) == 4);
	assert(unix_mprotect64(process, base, 1, UNIX64_PROT_READ) == 0);
	assert(copy_to_user64((void *) (base + 4094), "abcd", 4) == -14);
	assert(copy_from_user64(text, (void *) base, 4) == 0);
	assert(unix_mprotect64(process, base, 4096, 0) == 0);
	assert(copy_from_user64(text, (void *) base, 1) == -14);
	assert(unix_mprotect64(process, base, 4096, 7) == -95);
	assert(unix_mprotect64(process, base + 1, 4096, 1) == -22);
	assert(unix_mprotect64(process, base, 0, 1) == 0);
	assert(unix_mprotect64(process, base, 8193, 1) == -12);
	assert(unix_munmap64(process, base, 0) == -22 && unix_munmap64(process, base + 1, 1) == -22);
	assert(unix_munmap64(process, base, SIZE_MAX) == -22);
	assert(unix_munmap64(process, base, 4097) == 0);
	/* Only the leaf table stays. */
	assert(live_pages64 == live + 1 && !process->memory->mm_mutex.locked);
}

/* A call that sleeps between checking its buffer and filling it. */
static void mmap_leases64(struct PROCESS64 *process)
{
	const uintptr_t base = UNIX_MAP_BASE64;
	const uint64_t fixed = ANON64 | UNIX64_MAP_FIXED;
	struct USER_ACCESS64 access = {0};
	char text[16] = {0};
	size_t live = live_pages64;

	for (int kind = 0; kind < 4; kind++) {
		assert(unix_mmap64(process, base, 12288, RW64, fixed, 0, 0) == (int64_t) base);
		assert(user_access_begin64(&access, (void *) (base + 4090), 12, USER_WRITE64) == 0);
		/* Neighbours may come and go. */
		assert(unix_munmap64(process, base + 8192, 4096) == 0);
		assert(unix_mmap64(process, base + 8192, 4096, RW64, fixed, 0, 0) > 0);
		assert(copy_to_user_access64(&access, "0123456789ab", 12) == 0);
		if (kind == 0) { assert(unix_munmap64(process, base + 4096, 4096) == 0); }
		if (kind == 1) { assert(unix_mmap64(process, base + 4096, 4096, RW64, fixed, 0, 0) > 0); }
		if (kind == 2) { assert(unix_mprotect64(process, base + 4096, 4096, 1) == 0); }
		if (kind == 3) {
			assert(unix_munmap64(process, base, 12288) == 0 && live_pages64 == live);
		}
		/* Nothing old lands in what is there now. */
		assert(copy_to_user_access64(&access, "zzzzzzzzzzzz", 12) == -14);
		if (kind == 1) {
			assert(copy_from_user64(text, (void *) (base + 4096), 6) == 0);
			assert(memcmp(text, "\0\0\0\0\0", 6) == 0);
		}
		user_access_end64(&access);
		assert(unix_munmap64(process, base, 12288) == 0 && live_pages64 == live);
	}
}

#include "process_map_fixture64.h"

static void mmaps64(void)
{
	struct PROCESS64 *process = NULL;
	struct TASK64 task = {0};
	size_t empty = live_pages64;

	fixture64(); assert(prepare64(&process) == 0);
	process->state = PROCESS_RUNNING64; process->thread.task = &task;
	task.process = process; current_task64 = &task;
	irq_off64 = 1; assert(address_space_activate64(process->memory->space) == 0); irq_off64 = 0;
	unix_fixture64(); assert(exec_fixture64(process) == 0);
	mmap_calls64(process);
	mmap_leases64(process);
	file_maps_test64(process);
	/* Mappings end with the image. */
	assert(unix_mmap64(process, 0, 65536, RW64, ANON64, 0, 0) > 0);
	unix_fixture64(); assert(exec_fixture64(process) == 0);
	assert(!process64_user_range_valid((void *) UNIX_MAP_BASE64, 1));
	irq_off64 = 1; assert(address_space_activate64(NULL) == 0); irq_off64 = 0;
	task.process = NULL; process->thread.task = NULL; process->state = PROCESS_READY64;
	process->started = 0;
	assert(process64_discard_prepared(&process) == 0 && live_pages64 == empty);
	current_task64 = NULL;
}

#endif
