#include <block64.h>
#include <mutex64.h>
#include <stddef.h>
#include <stdint.h>

#define DEVICE_SECTORS 1000
#define PARTITION_LBA  100
#define PARTITION_SECTORS 400
#define SECOND_LBA 500

#define CHECK64(condition) do { \
	if (!(condition)) { \
		return __LINE__; \
	} \
} while (0)

static uint64_t fake_sectors = DEVICE_SECTORS;
static uint64_t last_lba;
static uint32_t last_count;
static uint32_t read_calls;
static uint32_t write_calls;
static int invalid_probe;
static int flush_calls;
static int flush_status;
/* Every transfer and flush runs with the device mutex held, never nested;
 * only block64_init() probes unlocked, before any filesystem exists.
 */
static int device_locked;
static int unlocked_io;
static int lock_status;

int mutex64_lock(struct MUTEX64 *mutex)
{
	(void) mutex;
	if (lock_status != 0 || device_locked) {
		return lock_status != 0 ? lock_status : -16;
	}
	device_locked = 1;
	return 0;
}

int mutex64_unlock(struct MUTEX64 *mutex)
{
	(void) mutex;
	device_locked = 0;
	return 0;
}

static void write32(uint8_t *p, uint32_t value)
{
	p[0] = (uint8_t) value;
	p[1] = (uint8_t) (value >> 8);
	p[2] = (uint8_t) (value >> 16);
	p[3] = (uint8_t) (value >> 24);
}

static void clear_sector(uint8_t *sector)
{
	uint32_t i;

	for (i = 0; i < BLOCK64_SECTOR_SIZE; i++) {
		sector[i] = 0;
	}
}

static int fake_read(uint64_t lba, uint32_t count, void *dst)
{
	uint8_t *sector = (uint8_t *) dst;

	if (!device_locked) {
		unlocked_io++;
	}
	read_calls++;
	last_lba = lba;
	last_count = count;
	if (fake_sectors != 0 &&
			(lba >= fake_sectors || count > fake_sectors - lba)) {
		invalid_probe = 1;
		return -1;
	}
	if (lba == 0 && count == 1) {
		/* Ending past the device, the FAT volume, an overlap of it, and an
		 * ext2 slice ending exactly at the device end.
		 */
		static const uint32_t table[4][3] = {
			{0x0c, DEVICE_SECTORS - 10, 20}, {0x0c, PARTITION_LBA, PARTITION_SECTORS},
			{0x83, PARTITION_LBA + PARTITION_SECTORS - 50, 100},
			{0x83, SECOND_LBA, DEVICE_SECTORS - SECOND_LBA},
		};

		clear_sector(sector);
		sector[510] = 0x55;
		sector[511] = 0xaa;
		for (uint32_t i = 0; i < 4; i++) {
			sector[446 + i * 16 + 4] = (uint8_t) table[i][0];
			write32(sector + 446 + i * 16 + 8, table[i][1]);
			write32(sector + 446 + i * 16 + 12, table[i][2]);
		}
#ifdef SUPERFLOPPY64
		/* Our boot sector also ends in 0x55aa: its bytes are no MBR. */
		sector[82] = 'F';
		sector[83] = 'A';
		sector[84] = 'T';
#endif
	} else if (lba == PARTITION_LBA && count == 1) {
		clear_sector(sector);
		sector[82] = 'F';
		sector[83] = 'A';
		sector[84] = 'T';
	}
	return 0;
}

static int fake_write(uint64_t lba, uint32_t count, const void *src)
{
	(void) src;
	if (!device_locked) {
		unlocked_io++;
	}
	write_calls++;
	last_lba = lba;
	last_count = count;
	return 0;
}

static uint64_t fake_sector_count(void)
{
	return fake_sectors;
}

static int fake_flush(void)
{
	if (!device_locked) {
		unlocked_io++;
	}
	flush_calls++;
	return flush_status;
}

const struct BLOCK64_OPS ahci64_ops = {
	"fake-ahci",
	fake_read,
	fake_write,
	fake_sector_count,
	fake_flush
};

const struct BLOCK64_OPS ata64_ops = {
	"fake-ata",
	fake_read,
	fake_write,
	fake_sector_count,
	fake_flush
};

const struct BLOCK64_OPS sdhci64_ops = {
	"fake-sdhci",
	fake_read,
	fake_write,
	fake_sector_count,
	fake_flush
};

int ahci64_probe(void)
{
	return 0;
}

int sdhci64_probe(void)
{
	return 0;
}

static int test_partition_and_capacity(void)
{
	uint8_t sector[BLOCK64_SECTOR_SIZE];
	uint32_t calls;

	CHECK64(block64_init() == 0);
	CHECK64(invalid_probe == 0);
	CHECK64(read_calls == 2);
	unlocked_io = 0;
	CHECK64(block64_part_base() == PARTITION_LBA);
	CHECK64(block64_sector_count() == PARTITION_SECTORS);

	CHECK64(block64_read(0, 1, sector) == 0);
	CHECK64(last_lba == PARTITION_LBA && last_count == 1);
	CHECK64(block64_read(PARTITION_SECTORS - 1, 1, sector) == 0);
	CHECK64(last_lba == PARTITION_LBA + PARTITION_SECTORS - 1 && last_count == 1);

	/* The volume ends at its partition, not at the device. */
	calls = read_calls;
	CHECK64(block64_read(PARTITION_SECTORS, 1, sector) == -1);
	CHECK64(block64_read(PARTITION_SECTORS - 1, 2, sector) == -1);
	CHECK64(block64_read(UINT64_MAX - 1, 2, sector) == -1);
	CHECK64(block64_read(UINT64_MAX - PARTITION_LBA + 1,
		1, sector) == -1);
	CHECK64(block64_read(0, 1, NULL) == -1);
	CHECK64(read_calls == calls);
	return 0;
}

static int test_slices(void)
{
	struct BLOCK64_SLICE slice;
	uint8_t sector[BLOCK64_SECTOR_SIZE];
	uint32_t calls = read_calls;

	/* Out-of-device and overlapping entries are dropped, not clipped. */
	CHECK64(block64_slice(0, &slice) == -2 && block64_slice(2, &slice) == -2);
	CHECK64(block64_slice(4, &slice) == -22 && block64_slice(1, NULL) == -22);
	CHECK64(block64_slice(1, &slice) == 0 && slice.start == PARTITION_LBA);
	CHECK64(slice.count == PARTITION_SECTORS && slice.type == 0x0c);
	CHECK64(block64_slice(3, &slice) == 0 && slice.start == SECOND_LBA);
	CHECK64(slice.count == DEVICE_SECTORS - SECOND_LBA && slice.type == 0x83);
	CHECK64(block64_slice_read(&slice, DEVICE_SECTORS - SECOND_LBA - 1, 1, sector) == 0);
	CHECK64(last_lba == DEVICE_SECTORS - 1);
	CHECK64(block64_slice_write(&slice, 0, 1, sector) == 0 && last_lba == SECOND_LBA);
	CHECK64(block64_slice_read(&slice, 0, 0, NULL) == 0);
	CHECK64(block64_slice_read(&slice, DEVICE_SECTORS - SECOND_LBA, 1, sector) == -22);
	CHECK64(block64_slice_write(&slice, 0, 1, NULL) == -22);
	CHECK64(block64_slice_read(NULL, 0, 1, sector) == -22);
	CHECK64(read_calls == calls + 1);
	return 0;
}

static int test_zero_count_and_write(void)
{
	uint8_t sector[BLOCK64_SECTOR_SIZE];
	uint32_t reads = read_calls;
	uint32_t writes = write_calls;

	CHECK64(block64_read(UINT64_MAX, 0, NULL) == 0);
	CHECK64(block64_write(UINT64_MAX, 0, NULL) == 0);
	CHECK64(read_calls == reads && write_calls == writes);

	CHECK64(block64_write(4, 1, sector) == 0);
	CHECK64(last_lba == PARTITION_LBA + 4 && last_count == 1);
	writes = write_calls;
	CHECK64(block64_write(PARTITION_SECTORS, 1, sector) == -1);
	CHECK64(block64_write(0, 1, NULL) == -1);
	CHECK64(write_calls == writes);
	return 0;
}

static int test_unknown_capacity(void)
{
	uint8_t sector[BLOCK64_SECTOR_SIZE];

	/* A device that stops reporting its size still bounds by the slice. */
	fake_sectors = 0;
	CHECK64(block64_sector_count() == PARTITION_SECTORS);
	CHECK64(block64_read(PARTITION_SECTORS - 1, 1, sector) == 0);
	CHECK64(last_lba == PARTITION_LBA + PARTITION_SECTORS - 1);
	CHECK64(block64_read(PARTITION_SECTORS, 1, sector) == -1);
	return 0;
}

int main(void)
{
	int status;
#ifdef SUPERFLOPPY64
	struct BLOCK64_SLICE slice;

	CHECK64(block64_init() == 0 && read_calls == 1);
	CHECK64(block64_part_base() == 0 && block64_sector_count() == DEVICE_SECTORS);
	for (unsigned int i = 0; i < BLOCK64_SLICES; i++) {
		CHECK64(block64_slice(i, &slice) == -2);
	}
	return 0;
#endif

	CHECK64(block64_flush() == -19);
	CHECK64(flush_calls == 0);
	status = test_partition_and_capacity();
	if (status != 0) {
		return status;
	}
	status = test_zero_count_and_write();
	if (status != 0) {
		return status;
	}
	status = test_slices();
	if (status != 0) {
		return status;
	}
	CHECK64(block64_flush() == 0 && flush_calls == 1);
	flush_status = -5;
	CHECK64(block64_flush() == -5 && flush_calls == 2);
	flush_status = -110;
	CHECK64(block64_flush() == -110 && flush_calls == 3);
	/* A failed device lock moves nothing and leaves the mutex free. */
	lock_status = -22;
	CHECK64(block64_flush() == -5 && flush_calls == 3);
	CHECK64(block64_write(0, 1, &status) == -1 && block64_read(0, 1, &status) == -1);
	lock_status = 0;
	CHECK64(!device_locked && block64_flush() == -110 && !device_locked);
	CHECK64(unlocked_io == 0);
	return test_unknown_capacity();
}
