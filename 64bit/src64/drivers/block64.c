/*
 * block64.c -- 저장 장치 전송 계층 고르기와 MBR slice
 *
 * 위쪽(캐시, 파일 시스템)은 파일 시스템 기준 LBA만 쓰고, 어느 컨트롤러가
 * 응답했는지는 끝까지 모른다. 전송 계층을 하나 더 붙이려면 struct
 * BLOCK64_OPS만 채우면 되고 위쪽은 그대로 둔다.
 */
#include <block64.h>
#ifdef __aarch64__
#include <arch/aarch64_boot64.h>
#endif
#include <mutex64.h>
#include <stddef.h>
#include <stdint.h>

static const struct BLOCK64_OPS *ops;
/* Transports program one controller with no locking of their own, and FAT
 * and ext2 reach it under different filesystem mutexes. Taken last: after
 * any filesystem mutex, never around one.
 */
static struct MUTEX64 device_mutex;
static struct BLOCK64_SLICE slices[BLOCK64_SLICES];
/* The FAT volume: one of slices[], or the whole device. */
static struct BLOCK64_SLICE volume;

static int range_valid(uint64_t lba, uint32_t count, uint64_t limit)
{
	if (lba > UINT64_MAX - (uint64_t) count) {
		return 0;
	}
	if (limit != 0 && (lba >= limit || (uint64_t) count > limit - lba)) {
		return 0;
	}
	return 1;
}

static int slice_io(const struct BLOCK64_SLICE *slice, uint64_t lba, uint32_t count,
	void *dst, const void *src)
{
	uint64_t physical;
	int status;

	if (ops == NULL) {
		return -5;
	}
	if (count == 0) {
		return 0;
	}
	if (slice == NULL || (dst == NULL && src == NULL) ||
			range_valid(lba, count, slice->count) == 0 ||
			slice->start > UINT64_MAX - lba) {
		return -22;
	}
	physical = slice->start + lba;
	if (range_valid(physical, count, ops->sector_count()) == 0) {
		return -22;
	}
	if (mutex64_lock(&device_mutex) != 0) {
		return -5;
	}
	status = src != NULL ? ops->write(physical, count, src) : ops->read(physical, count, dst);
	(void) mutex64_unlock(&device_mutex);
	return status != 0 ? -5 : 0;
}

static uint32_t read32(const uint8_t *p)
{
	return (uint32_t) p[0] | ((uint32_t) p[1] << 8) |
		((uint32_t) p[2] << 16) | ((uint32_t) p[3] << 24);
}

static int looks_like_fat(const uint8_t *sector)
{
	/* 파일 시스템 종류 문자열: FAT12/16은 0x36, FAT32는 0x52에 있다. */
	return (sector[54] == 'F' && sector[55] == 'A' && sector[56] == 'T') ||
		(sector[82] == 'F' && sector[83] == 'A' && sector[84] == 'T');
}

static int overlaps(const struct BLOCK64_SLICE *a, const struct BLOCK64_SLICE *b)
{
	return a->start < b->start + b->count && b->start < a->start + a->count;
}

/* 섹터 0이 FAT 부트 섹터면 슈퍼플로피다. 우리 부트 섹터도 0x55aa로 끝나므로
   그 검사 없이 MBR로 읽으면 부트 코드가 파티션 항목으로 보인다. */
static void read_table(void)
{
	uint8_t sector[BLOCK64_SECTOR_SIZE];
	uint64_t total = ops->sector_count();
	uint32_t i;

	volume = (struct BLOCK64_SLICE) {0, total, 0};
	if (range_valid(0, 1, total) == 0 || ops->read(0, 1, sector) != 0 ||
			sector[510] != 0x55 || sector[511] != 0xaa || looks_like_fat(sector)) {
		return;
	}
	for (i = 0; i < BLOCK64_SLICES; i++) {
		const uint8_t *entry = sector + 446 + i * 16;
		struct BLOCK64_SLICE slice = {read32(entry + 8), read32(entry + 12), entry[4]};
		/* A zero count stays an empty entry, never an unbounded slice. */
		int valid = slice.type != 0 && slice.start != 0 &&
			range_valid(slice.start, 1, total) &&
			(total == 0 || slice.count <= total - slice.start);

		for (uint32_t j = 0; valid && j < i; j++) {
			if (slices[j].count != 0 && overlaps(&slice, &slices[j])) { valid = 0; }
		}
		if (valid) { slices[i] = slice; }
	}
	for (i = 0; i < BLOCK64_SLICES; i++) {
		if (slices[i].count != 0 && ops->read(slices[i].start, 1, sector) == 0 &&
				looks_like_fat(sector)) {
			volume = slices[i];
			return;
		}
	}
}

int block64_init(void)
{
	if (ops != NULL) {
		return 0;
	}
#ifdef __aarch64__
	if (aarch64_block_probe64(&ops)) { return -1; }
#else
	ops = ahci64_probe() == 0 ? &ahci64_ops : &ata64_ops;
#endif
	read_table();
	return 0;
}

const char *block64_transport(void)
{
	return ops == NULL ? "none" : ops->name;
}

int block64_slice(unsigned int index, struct BLOCK64_SLICE *out)
{
	if (index >= BLOCK64_SLICES || out == NULL) {
		return -22;
	}
	if (slices[index].count == 0) {
		return -2;
	}
	*out = slices[index];
	return 0;
}

int block64_slice_read(const struct BLOCK64_SLICE *slice, uint64_t lba, uint32_t count,
	void *dst)
{
	return slice_io(slice, lba, count, dst, NULL);
}

int block64_slice_write(const struct BLOCK64_SLICE *slice, uint64_t lba, uint32_t count,
	const void *src)
{
	return slice_io(slice, lba, count, NULL, src);
}

uint64_t block64_part_base(void)
{
	return volume.start;
}

uint64_t block64_sector_count(void)
{
	return ops == NULL ? 0 : volume.count;
}

int block64_read(uint64_t lba, uint32_t count, void *dst)
{
	return block64_slice_read(&volume, lba, count, dst) != 0 ? -1 : 0;
}

int block64_write(uint64_t lba, uint32_t count, const void *src)
{
	return block64_slice_write(&volume, lba, count, src) != 0 ? -1 : 0;
}

int block64_flush(void)
{
	int status;

	if (ops == NULL) {
		return -19;
	}
	if (ops->flush == NULL) {
		return -95;
	}
	status = mutex64_lock(&device_mutex);
	if (status != 0) {
		return -5;
	}
	status = ops->flush();
	(void) mutex64_unlock(&device_mutex);
	return status;
}
