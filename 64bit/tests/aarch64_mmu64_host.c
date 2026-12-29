/* Test real table mutations and cache walks; only privileged CPU operations are hooks. */
#define AARCH64_MMU_HOST_TEST
#define AARCH64_CACHE_HOST_TEST
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../src64/arch/aarch64/mmu64.c"

#ifdef TEST_VIRT64
#define BASE64 0x40000000ULL
#else
#define BASE64 0ULL
#endif

uint64_t platform_irq_save64(void) { return 0; }
void platform_irq_restore64(uint64_t state) { assert(!state); }

static void pool64(void)
{
	const uintptr_t start = 0xffffff8000800000ULL + BASE64;
	const uintptr_t end = 0xffffff8020000000ULL + BASE64;

	assert(!aarch64_ram_span64(BASE64 - 1, 1));
	assert(aarch64_ram_span64(BASE64, 1ULL << 30));
	assert(aarch64_ram_span64(BASE64 + 0x3ffff000, 4096));
	assert(!aarch64_ram_span64(BASE64 + 0x3ffff000, 4097));
	assert(!aarch64_ram_span64(BASE64 + 0x40000000, 1));
	assert(!aarch64_ram_span64(BASE64, SIZE_MAX));
	init_memory64();
	assert(memman64.pool_start == start && memman64.pool_end == end);
	assert(memman64_alloc_4k(&memman64, 4096) == start);
	assert(memman64_alloc_at_4k(&memman64, end - 4096, 4096) == end - 4096);
	assert(!memman64_alloc_at_4k(&memman64, end, 4096));
	assert(memman64_total(&memman64) == end - start - 8192);
}

static unsigned int tlbs64, lines64, syncs64;
static uint64_t ctr64 = (4ULL << 16) | 3U; /* D=64, I=32 bytes. */
static uintptr_t addresses64[32];
static unsigned int operations64[32];

void a64_test_tlb64(void) { tlbs64++; }
void arch64_panic_blink(int code) { (void) code; assert(0); }
uint64_t a64_cache_ctr64(void) { return ctr64; }
void a64_cache_line64(uintptr_t address, unsigned int operation)
{
	assert(lines64 < 32);
	addresses64[lines64] = address; operations64[lines64++] = operation;
}
void a64_cache_sync64(unsigned int instruction)
{
	assert(instruction <= 1); syncs64++;
	if (instruction) { assert(lines64 && operations64[lines64 - 1] == 3); }
}
static void tables64(void)
{
	static uint64_t before[USER_L3_TABLES][TABLE_ENTRIES];
	static uint64_t before_l2[TABLE_ENTRIES];
	unsigned int tlbs;

	arch64_user_unmap_all();
	assert(arch64_user_map_range(4095, 2, 1) == 0);
	assert((user_l3[0][0] & DESC_ADDRESS_MASK) == BASE64);
	assert((user_l3[0][0] & DESC_UXN) == 0 && user_l3[0][1] != 0);
	assert(arch64_user_map_range(0, 1, 0) == 0 && (user_l3[0][0] & DESC_UXN));
	for (unsigned int i = 1; i < USER_L3_TABLES; i++) {
		assert(arch64_user_map_range(i * L2_SPAN, 1, 0) == 0);
	}
	memcpy(before, user_l3, sizeof(before)); memcpy(before_l2, user_l2, sizeof(before_l2));
	tlbs = tlbs64;
	assert(arch64_user_map_range(8 * L2_SPAN - 1U, 2, 1) == -12);
	assert(memcmp(before, user_l3, sizeof(before)) == 0);
	assert(memcmp(before_l2, user_l2, sizeof(before_l2)) == 0 && tlbs64 == tlbs);
	assert(arch64_user_map_range(UINTPTR_MAX - 4U, 8, 0) == -22);
	assert(arch64_user_map_range(LOW_RAM_SIZE - 1U, 2, 0) == -22);
	assert(arch64_user_map_range(LOW_RAM_SIZE, SIZE_MAX, 0) == -22);
	assert(arch64_user_map_range(0, 0, 0) == -22);
	assert(arch64_user_map_range(0, 1, 2) == -22);
	assert(tlbs64 == tlbs && memcmp(before, user_l3, sizeof(before)) == 0);
	user_l3_index[0] = 512;
	assert(arch64_user_map_range(0, 1, 0) == -22 && tlbs64 == tlbs);
	arch64_user_unmap_all();
	assert(arch64_user_map_range(LOW_RAM_SIZE - 1U, 1, 1) == 0);
	assert(user_l3_index[0] == 511 && user_l3[0][511] != 0);
	arch64_user_unmap_all();
	assert(arch64_user_map_range(0, 9 * L2_SPAN, 1) == -12);
	assert(user_l1[0] == 0 && user_l3_index[0] == 0xffffU);
}
static void cache64(void)
{
	assert(a64_cache_walk64(63, 2, A64_CACHE_CLEAN64) == 0);
	assert(lines64 == 2 && addresses64[0] == 0 && addresses64[1] == 64 && syncs64 == 0);
	lines64 = 0;
	assert(a64_cache_dma64((const void *) (UINTPTR_MAX - 1U), 1, 1) == 0);
	assert(lines64 == 1 && addresses64[0] == (UINTPTR_MAX & ~(uintptr_t) 63U));
	assert(operations64[0] == A64_CACHE_INVALIDATE64 && syncs64 == 1);
	lines64 = syncs64 = 0;
	assert(a64_cache_walk64(UINTPTR_MAX - 1U, 2, 0) == -22);
	assert(a64_cache_walk64(64, 0, 0) == -22);
	assert(a64_cache_walk64(64, 1, 4) == -22 && lines64 == 0);
	arch64_sync_user_code(BASE64 + 63, 2);
	assert(lines64 == 4 && syncs64 == 2);
	assert(addresses64[0] == ARCH64_KERNEL_VA_BASE + BASE64 &&
		addresses64[1] == ARCH64_KERNEL_VA_BASE + BASE64 + 64U);
	assert(addresses64[2] == ARCH64_KERNEL_VA_BASE + BASE64 + 32U &&
		addresses64[3] == ARCH64_KERNEL_VA_BASE + BASE64 + 64U);
	assert(operations64[0] == 2 && operations64[2] == 3);
	lines64 = syncs64 = 0;
	arch64_sync_user_code(UINTPTR_MAX, SIZE_MAX);
	arch64_sync_user_code(BASE64 + LOW_RAM_SIZE - 1U, 2);
	arch64_sync_user_code(BASE64 - 1, 1);
	arch64_sync_user_code(0, 0);
	assert(!lines64 && !syncs64);
	ctr64 = (15ULL << 16) | 15U;
	assert(a64_cache_walk64(UINTPTR_MAX - 1U, 1, 0) == 0 && lines64 == 1);
}
int main(void)
{
	struct VIRT_BOARD64 board = {
		.ram = { 0x40000000, 0x80000000 },
		.uart = { 0x9000000, 0x9001000 },
		.distributor = { 0x8000000, 0x8010000 },
		.cpu = { 0x8010000, 0x8020000 },
		.fw_cfg = { 0x9020000, 0x9020018 }
	};

	pool64(); tables64(); cache64();
	for (size_t i = 0; i < 32; i++) {
		uintptr_t start = 0xa000000 + i * 512;

		board.slots[i] = (struct VIRT_RANGE64) { start, start + 512 };
	}
	board.slots[31].end = 0x40000001;
	assert(virt_mmu_init64(&board) == -22);
	board.slots[31].end = 0xb000000;
	assert(virt_mmu_init64(&board) == -12);
	assert(!bootstrap_l1[0] && !ttbr1_l1[1] && !mmio_l2[72] && !mmio_l3[0][0]);
	board.slots[31].end = 0xa004000;
	assert(!virt_mmu_init64(&board));
	assert(virt_mmu_init64(&board) == -16);
	assert(bootstrap_l1[1] == ((uintptr_t) low_l2 | 3));
	assert(bootstrap_l1[0] == ((uintptr_t) mmio_l2 | 3));
	assert(!memcmp(bootstrap_l1, ttbr1_l1, sizeof(ttbr1_l1)));
	assert(low_l3[0][0] == UINT64_C(0x0040000040000703));
	assert(low_l3[511][511] == UINT64_C(0x004000007ffff703));
	assert(mmio_l2[72] == ((uintptr_t) mmio_l3[0] | 3));
	assert(mmio_l3[0][0] == UINT64_C(0x0060000009000407));
	assert(mmio_l3[0][32] == UINT64_C(0x0060000009020407));
	assert(mmio_l3[1][31] == UINT64_C(0x006000000801f407));
	assert(mmio_l3[2][3] == UINT64_C(0x006000000a003407));
	assert(!mmio_l3[2][4] && !mmio_l3[1][32]);
	assert(!mmio_l3[0][1] && !mmio_l2[71] && !mmio_l2[73]);

	/* Simulate a second cold boot with Pi MMIO ownership. */
	memset(bootstrap_l1, 0, sizeof(bootstrap_l1));
	memset(ttbr1_l1, 0, sizeof(ttbr1_l1));
	memset(mmio_l2, 0, sizeof(mmio_l2));
	memset(mmio_l3, 0, sizeof(mmio_l3));
	arch64_mmu_init();
	assert(bootstrap_l1[0] == ((uintptr_t) low_l2 | 3) && !bootstrap_l1[1]);
	/* Frozen boot PTE: last first-GiB page, AF/shareable/UXN, executable at EL1. */
	assert(low_l3[511][511] == UINT64_C(0x004000003ffff703));
	assert(map_device_window64(MAILBOX_BASE, 5) == -22);
	assert(map_device_window64(MAILBOX_BASE, 1) == -22);
	assert(map_device_window64(UINT64_MAX, 0) == -22);
	assert(map_device_window64(0, 0) == -22);
	puts("aarch64 MMU/cache: PASS");
	return 0;
}
