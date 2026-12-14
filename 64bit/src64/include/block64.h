#ifndef MOWKOW64_BLOCK64_H
#define MOWKOW64_BLOCK64_H

#include <stdint.h>

#define BLOCK64_SECTOR_SIZE 512

/* 저장 장치 전송 계층 하나. 여기 LBA는 절대값이다. 파티션 시작 위치는
   block64_read/block64_write가 넘기기 전에 더한다. */
struct BLOCK64_OPS {
	const char *name;
	int (*read)(uint64_t lba, uint32_t count, void *dst);
	int (*write)(uint64_t lba, uint32_t count, const void *src);
	uint64_t (*sector_count)(void);
	int (*flush)(void); /* 0 or negative errno, unlike legacy read/write. */
};

/* A device LBA range one volume owns. count 0 means unbounded: a
 * superfloppy on a device that does not report its size.
 */
struct BLOCK64_SLICE {
	uint64_t start;
	uint64_t count;
	uint8_t type;	/* MBR partition type; 0 for the whole device */
};

#define BLOCK64_SLICES 4

/* 전송 계층을 고르고(AHCI가 있으면 AHCI, 없으면 ATA PIO) 파티션 표를
   읽는다. 이 파일의 다른 함수보다 먼저 불러야 한다.
   Sector 0 that is a FAT boot sector marks a superfloppy without slices.
   Otherwise a 0x55aa sector 0 is an MBR: each primary entry with a type, a
   nonzero start and count, no overflow, inside the device and overlapping
   no earlier slice becomes slice i. The FAT volume is the first slice whose
   first sector is a FAT boot sector, else the whole device. */
int block64_init(void);
const char *block64_transport(void);
/* Copy MBR slice `index`: 0, -EINVAL for an index past BLOCK64_SLICES, or
 * -ENOENT for an empty or rejected entry. Fixed after block64_init().
 */
int block64_slice(unsigned int index, struct BLOCK64_SLICE *out);
/* Task context. Slice-relative I/O, translated to a device LBA exactly once.
 * count 0 is a no-op success; a NULL buffer or a range past the slice or
 * device is -EINVAL, a transfer failure -EIO. Transfers and flushes are
 * serialized by a device mutex taken after any filesystem mutex.
 */
int block64_slice_read(const struct BLOCK64_SLICE *slice, uint64_t lba, uint32_t count,
	void *dst);
int block64_slice_write(const struct BLOCK64_SLICE *slice, uint64_t lba, uint32_t count,
	const void *src);
/* The FAT volume slice's first device LBA. */
uint64_t block64_part_base(void);
/* 볼륨의 전체 섹터 수(slice 크기). 장치가 크기를 알려 주지 않으면 0. */
uint64_t block64_sector_count(void);
/* FAT volume slice I/O with the legacy -1 failure. count가 0이면 버퍼와
   LBA를 검사하거나 전송하지 않는 성공 no-op이다. */
int block64_read(uint64_t lba, uint32_t count, void *dst);
int block64_write(uint64_t lba, uint32_t count, const void *src);
/* Task context, after the caller's software writeback; serialized with
 * transfers by the device mutex. Returns 0 or a negative errno; an absent
 * durability hook is an error.
 */
int block64_flush(void);

extern const struct BLOCK64_OPS ata64_ops;
extern const struct BLOCK64_OPS ahci64_ops;
extern const struct BLOCK64_OPS sdhci64_ops;
/* AHCI 컨트롤러를 찾아 포트를 열었으면 0 */
int ahci64_probe(void);
/* BCM2712 SDHCI에서 부팅 SD 카드를 초기화했으면 0 */
int sdhci64_probe(void);

#endif
