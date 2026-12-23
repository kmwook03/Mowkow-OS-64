#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src64/kernel/fd64.c"
#include "../src64/kernel/fd64_fat.c"
#include "../src64/kernel/fd64_dir.c"
#include "../src64/kernel/vfs64.c"
#include "../src64/kernel/vfs_fat64.c"
#include "../src64/kernel/vfs_path64.c"

#include "vfs_user64.h"

#define CHECK64(condition) do { \
	if (!(condition)) { \
		fprintf(stderr, "directory check failed at line %d\n", __LINE__); \
		return __LINE__; \
	} \
} while (0)

#define TEST_SECTORS 32U
#define TEST_MAX_CLUSTER 12U

static uint8_t sectors[TEST_SECTORS][FD64_SECTOR_SIZE];
static uint32_t fail_meta_lba;
static uint32_t fail_meta_after;
static uint32_t meta_matches;
static uint32_t fail_data_lba;
static uint32_t flush_calls;
static uint32_t fail_read_lba64 = UINT32_MAX;
static int truncate_order_seen;
static int fail_flush64;
static int device_flush_status64;
static uint32_t device_flush_calls64;
static uint32_t flushes_at_device64;
static uint32_t mutex_depth;

int mutex64_lock(struct MUTEX64 *mutex)
{
	if (mutex == NULL || mutex_depth != 0) {
		return -1;
	}
	mutex_depth = 1;
	return 0;
}

int mutex64_unlock(struct MUTEX64 *mutex)
{
	if (mutex == NULL || mutex_depth != 1) {
		return -1;
	}
	mutex_depth = 0;
	return 0;
}

static uint32_t fat_get(uint32_t cluster);

static int irq_depth64;
uint64_t platform_irq_save64(void) { return (uint64_t) irq_depth64++; }
void platform_irq_restore64(uint64_t state)
{
	if ((uint64_t) --irq_depth64 != state) { irq_depth64 = -1000; }
}

int cache64_init(void)
{
	return 0;
}

uint64_t block64_sector_count(void)
{
	return TEST_SECTORS;
}

uint8_t *cache64_get(uint32_t lba, int mode)
{
	if (mode == CACHE64_READ && lba == fail_read_lba64) { return NULL; }
	if (lba >= TEST_SECTORS ||
			(mode != CACHE64_READ && mode != CACHE64_WRITE &&
			mode != CACHE64_WRITE_META)) {
		return NULL;
	}
	if (mode == CACHE64_WRITE_META && lba == fail_meta_lba) {
		if (meta_matches++ == fail_meta_after) {
			fail_meta_lba = UINT32_MAX;
			return NULL;
		}
	}
	if (mode == CACHE64_WRITE && lba == fail_data_lba) {
		fail_data_lba = UINT32_MAX;
		return NULL;
	}
	return sectors[lba];
}

int cache64_flush(uint32_t start, uint32_t end, int meta)
{
	const struct FDINFO64 *entry;

	(void) start;
	(void) end;
	(void) meta;
	flush_calls++;
	if (fail_flush64 > 0) {
		fail_flush64--;
		return -1;
	}
	if (flush_calls == 1) {
		entry = (const struct FDINFO64 *) sectors[fd64_data_lba];
		if (entry->size == 0 && fd64_info_cluster(entry) == 0 &&
				fat_get(3) == 4) {
			truncate_order_seen = 1;
		}
	}
	return 0;
}

int block64_flush(void)
{
	if (mutex_depth != 1) { return -99; }
	device_flush_calls64++;
	flushes_at_device64 = flush_calls;
	return device_flush_status64;
}

static void write32(uint8_t *p, uint32_t value)
{
	p[0] = (uint8_t) value;
	p[1] = (uint8_t) (value >> 8);
	p[2] = (uint8_t) (value >> 16);
	p[3] = (uint8_t) (value >> 24);
}

static uint32_t fat_get(uint32_t cluster)
{
	return fd64_read32(sectors[fd64_reserved_sectors] +
		cluster * sizeof(uint32_t)) & FD64_FAT_MASK;
}

static void fat_set(uint32_t cluster, uint32_t value)
{
	write32(sectors[fd64_reserved_sectors] +
		cluster * sizeof(uint32_t), value);
}

static void reset_volume(void)
{
	struct FDINFO64 *entry;
	uint32_t i;
	uint32_t j;

	for (i = 0; i < sizeof(sectors); i++) {
		((uint8_t *) sectors)[i] = 0;
	}
	fd64_bytes_per_sector = FD64_SECTOR_SIZE;
	fd64_sectors_per_cluster = 1;
	fd64_reserved_sectors = 1;
	fd64_fat_count = 1;
	fd64_sectors_per_fat = 1;
	fd64_root_cluster = 2;
	fd64_data_lba = 4;
	fd64_total_sectors = TEST_SECTORS;
	fd64_max_cluster = TEST_MAX_CLUSTER;
	fd64_alloc_hint = 3;
	fd64_initialized = 1;
	fd64_read_only = 0;
	fail_meta_lba = UINT32_MAX;
	fail_meta_after = 0;
	meta_matches = 0;
	fail_data_lba = UINT32_MAX;
	flush_calls = 0;
	fail_read_lba64 = UINT32_MAX;
	truncate_order_seen = 0;
	fail_flush64 = 0;
	device_flush_status64 = 0;
	device_flush_calls64 = flushes_at_device64 = 0;
	fat_set(2, FD64_FAT_LAST);
	for (i = 0; i < FD64_SECTOR_SIZE / sizeof(struct FDINFO64); i++) {
		entry = (struct FDINFO64 *) sectors[fd64_data_lba] + i;
		for (j = 0; j < sizeof(*entry); j++) {
			((uint8_t *) entry)[j] = 0;
		}
		entry->name[0] = 'A';
		entry->type = 0x20;
	}
}

static void reset_empty_root(void)
{
	uint32_t i;

	reset_volume();
	for (i = 0; i < FD64_SECTOR_SIZE; i++) {
		sectors[fd64_data_lba][i] = 0;
	}
}

static int test_name_policy(void)
{
	static const char *const invalid[] = {
		".", "..", "trailing.", "trailing ", "bad\"name", "bad*name",
		"bad/name", "bad:name", "bad<name", "bad>name", "bad?name",
		"bad\\name", "bad|name", "bad\001name"
	};
	char maximum[FD64_LFN_MAX_UNITS + 1];
	char too_many_units[FD64_LFN_MAX_UNITS + 2];
	char too_many_bytes[FD64_NAME_MAX + 1];
	struct FDHANDLE64 fh;
	uint32_t i;

	for (i = 0; i < FD64_LFN_MAX_UNITS; i++) {
		maximum[i] = 'a';
		too_many_units[i] = 'b';
	}
	maximum[FD64_LFN_MAX_UNITS] = '\0';
	too_many_units[FD64_LFN_MAX_UNITS] = 'b';
	too_many_units[FD64_LFN_MAX_UNITS + 1] = '\0';
	for (i = 0; i < FD64_NAME_MAX; i++) {
		too_many_bytes[i] = 'c';
	}
	too_many_bytes[FD64_NAME_MAX] = '\0';

	reset_empty_root();
	CHECK64(fd64_dir_create(&fh, maximum) == 1);
	reset_empty_root();
	CHECK64(fd64_dir_create(&fh, too_many_units) == 0);
	CHECK64(fd64_dir_create(&fh, too_many_bytes) == 0);
	for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		reset_empty_root();
		CHECK64(fd64_dir_create(&fh, invalid[i]) == 0);
		CHECK64(sectors[fd64_data_lba][0] == 0);
	}

	reset_empty_root();
	CHECK64(fd64_dir_create(&fh, "Report.txt") == 1);
	CHECK64(fd64_dir_create(&fh, "report.TXT") == 0);
	CHECK64(fd64_dir_create(&fh, "Report.txt") == 0);
	CHECK64(fd64_file_count() == 1);
	return 0;
}

static int test_unicode_names64(void)
{
	const char *split = "aaaaaaaaaaaa\xf0\x9f\x98\x80.txt";
	const char *other = "aaaaaaaaaaaa\xf0\x9f\x98\x81.txt";
	const char *const invalid[] = {
		"\xc2", "\xe0\x80\x80", "\xed\xa0\x80", "\xf4\x90\x80\x80",
	};
	struct FDHANDLE64 fh;
	struct FDHANDLE64 second;
	struct FDINFO64 info;
	char name[FD64_NAME_MAX];
	char maximum[26 * 4 + 1];
	char too_long[27 * 4 + 1];
	char alias[13];
	uint8_t snapshot[sizeof(sectors)];
	uint8_t *raw;
	uint32_t offset;

	reset_empty_root();
	CHECK64(fd64_create(&fh, split) == 1);
	CHECK64(fd64_file_at(0, &info, name, sizeof(name)) == 1);
	CHECK64(strcmp(name, split) == 0);
	CHECK64(fd64_open(&second, split) == 1);
	CHECK64(second.dir.cluster == fh.dir.cluster && second.dir.offset == fh.dir.offset);
	/* Verify a pair split across LFN entries without joining scalar halves. */
	raw = sectors[fd64_data_lba];
	CHECK64(raw[0] == (LFN_LAST | 2));
	CHECK64(fd64_read16(raw + lfn_unit_offset(0)) == 0xde00);
	CHECK64(raw[32] == 1);
	CHECK64(fd64_read16(raw + 32 + lfn_unit_offset(12)) == 0xd83d);
	CHECK64(fd64_create(&second, other) == 1);
	CHECK64(fd64_file_count() == 2);
	CHECK64(fd64_file_at(1, &info, name, sizeof(name)) == 1);
	CHECK64(strcmp(name, other) == 0);
	CHECK64(fd64_open(&second, other) == 1);
	CHECK64(second.dir.offset != fh.dir.offset);
	CHECK64(fd64_write(&fh, "x", 1) == 1);
	memcpy(snapshot, sectors, sizeof(sectors));
	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		CHECK64(fd64_open(&second, invalid[i]) == 0);
		CHECK64(fd64_create(&second, invalid[i]) == 0);
		CHECK64(memcmp(snapshot, sectors, sizeof(sectors)) == 0);
	}

	/* Corrupt the low half into a high half: list uses the intact 8.3 alias,
	 * and the malformed long name can no longer open the file.
	 */
	short_name_text(&fh.info, alias, sizeof(alias));
	offset = lfn_unit_offset(0);
	raw[offset] = 0x00;
	raw[offset + 1] = 0xd8;
	CHECK64(fd64_file_at(0, &info, name, sizeof(name)) == 1);
	CHECK64(strcmp(name, alias) == 0);
	CHECK64(fd64_open(&second, split) == 0);
	CHECK64(fd64_open(&second, alias) == 1 && second.info.size == 1);
	/* A NUL after the high half also truncates the pair and forces fallback. */
	raw[offset + 1] = 0;
	CHECK64(fd64_file_at(0, &info, name, sizeof(name)) == 1);
	CHECK64(strcmp(name, alias) == 0);

	for (size_t i = 0; i < 27; i++) {
		memcpy(too_long + i * 4, "\xf0\x9f\x98\x80", 4);
	}
	too_long[sizeof(too_long) - 1] = '\0';
	memcpy(maximum, too_long, sizeof(maximum) - 1);
	maximum[sizeof(maximum) - 1] = '\0';
	reset_empty_root();
	CHECK64(fd64_create(&fh, maximum) == 1);
	CHECK64(fd64_file_at(0, &info, name, sizeof(name)) == 1);
	CHECK64(strcmp(name, maximum) == 0);
	CHECK64(fd64_open(&second, maximum) == 1);
	memcpy(snapshot, sectors, sizeof(sectors));
	CHECK64(fd64_open(&second, too_long) == 0);
	CHECK64(fd64_create(&second, too_long) == 0);
	CHECK64(memcmp(snapshot, sectors, sizeof(sectors)) == 0);
	/* Reject a malformed suffix before its first eight bytes can match an
	 * existing short alias and trigger create's truncate behavior.
	 */
	reset_empty_root();
	CHECK64(fd64_create(&fh, "abcdefgh") == 1);
	CHECK64(fd64_write(&fh, "keep", 4) == 4);
	memcpy(snapshot, sectors, sizeof(sectors));
	CHECK64(fd64_create(&second, "abcdefgh\xed\xa0\x80") == 0);
	CHECK64(memcmp(snapshot, sectors, sizeof(sectors)) == 0);
	return 0;
}

static int test_file_size_and_seek_bounds(void)
{
	struct FDINFO64 *entry;
	struct FDHANDLE64 fh;
	const char byte = 'x';

	reset_empty_root();
	entry = (struct FDINFO64 *) sectors[fd64_data_lba];
	memcpy(entry->name, "BOUNDS  ", sizeof(entry->name));
	memcpy(entry->ext, "TXT", sizeof(entry->ext));
	entry->type = 0x20;
	memset(&fh, 0, sizeof(fh));
	fh.info = *entry;
	fh.dir.cluster = 2;
	if (SIZE_MAX > UINT32_MAX) {
		CHECK64(fd64_write_checked(&fh, &byte, (size_t) UINT32_MAX + 1) == -27);
		CHECK64(fh.pos == 0 && fh.info.size == 0);
	}
	/* Another handle may shrink the file under this cursor: reload clamps it. */
	fh.pos = UINT32_MAX;
	CHECK64(fd64_seek_checked(&fh, INT64_MIN, 1) == -22 && fh.pos == UINT32_MAX);
	CHECK64(fd64_seek_checked(&fh, 0, 1) == 0 && fh.pos == 0);
	CHECK64(fd64_write(&fh, &byte, 1) == 1 && fh.pos == 1 && entry->size == 1);
	return 0;
}

static int test_zero_failure_rollback(void)
{
	struct FDHANDLE64 fh;

	reset_volume();
	fail_meta_lba = fd64_data_lba + 1;
	fail_meta_after = 0;
	CHECK64(fd64_dir_create(&fh, "new.txt") == 0);
	CHECK64(fat_get(2) == FD64_FAT_LAST);
	CHECK64(fat_get(3) == 0);
	CHECK64(fd64_alloc_hint == 3);
	CHECK64(fd64_read_only == 0);
	return 0;
}

static int test_entry_failure_rollback(void)
{
	struct FDHANDLE64 fh;

	reset_volume();
	fail_meta_lba = fd64_data_lba + 1;
	fail_meta_after = 1;
	CHECK64(fd64_dir_create(&fh, "new.txt") == 0);
	CHECK64(fat_get(2) == FD64_FAT_LAST);
	CHECK64(fat_get(3) == 0);
	CHECK64(sectors[fd64_data_lba + 1][0] == 0);
	CHECK64(fd64_read_only == 0);
	return 0;
}

static int test_success_and_read_only(void)
{
	struct FDHANDLE64 fh;

	reset_volume();
	CHECK64(fd64_dir_create(&fh, "new.txt") == 1);
	CHECK64(fat_get(2) == 3);
	CHECK64(fat_get(3) == FD64_FAT_LAST);
	CHECK64(fh.dir.cluster == 3);
	CHECK64(fh.info.name[0] == 'N');
	fd64_read_only = 1;
	CHECK64(fd64_dir_create(&fh, "blocked.txt") == 0);
	CHECK64(fd64_write_checked(&fh, "x", 1) == -30);
	return 0;
}

static int test_write_allocation_rollback(void)
{
	struct FDHANDLE64 before;
	struct FDHANDLE64 fh;
	const char byte = 'x';

	reset_volume();
	fh.info = *(struct FDINFO64 *) sectors[fd64_data_lba];
	fd64_info_set_cluster(&fh.info, 0);
	fh.info.size = 0;
	fh.dir.cluster = 2;
	fh.dir.offset = 0;
	fh.pos = 0;
	fh.cluster = 0;
	before = fh;
	fail_data_lba = fd64_data_lba + 1;
	CHECK64(fd64_write_checked(&fh, &byte, 1) == -5);
	CHECK64(fat_get(3) == 0);
	CHECK64(fd64_info_cluster(&fh.info) ==
		fd64_info_cluster(&before.info));
	CHECK64(fh.pos == before.pos);
	CHECK64(fd64_read_only == 0);
	/* A full FAT is ENOSPC; an unreadable FAT may hide space and is EIO. */
	for (uint32_t cluster = 3; cluster <= TEST_MAX_CLUSTER; cluster++) {
		fat_set(cluster, FD64_FAT_LAST);
	}
	CHECK64(fd64_write_checked(&fh, &byte, 1) == -28);
	fat_set(TEST_MAX_CLUSTER, 0);
	fail_read_lba64 = fd64_reserved_sectors;
	CHECK64(fd64_write_checked(&fh, &byte, 1) == -5);
	fail_read_lba64 = UINT32_MAX;
	CHECK64(fd64_info_cluster(&fh.info) == 0 && fh.pos == before.pos);
	CHECK64(fd64_read_only == 0 && fat_get(TEST_MAX_CLUSTER) == 0);
	return 0;
}

static int test_truncate_detaches_before_free(void)
{
	struct FDINFO64 *entry;
	struct FDHANDLE64 fh;

	reset_volume();
	entry = (struct FDINFO64 *) sectors[fd64_data_lba];
	fd64_info_set_cluster(entry, 3);
	entry->size = 2 * FD64_SECTOR_SIZE;
	fat_set(3, 4);
	fat_set(4, FD64_FAT_LAST);
	fh.info = *entry;
	fh.dir.cluster = 2;
	fh.dir.offset = 0;
	fh.pos = 0;
	fh.cluster = 3;
	CHECK64(fd64_truncate(&fh, 0) == 0);
	CHECK64(truncate_order_seen == 1);
	CHECK64(flush_calls == 6);
	CHECK64(fd64_info_cluster(entry) == 0);
	CHECK64(entry->size == 0);
	CHECK64(fat_get(3) == 0);
	CHECK64(fat_get(4) == 0);
	return 0;
}

static int test_checked_io64(void)
{
	struct FDHANDLE64 fh, saved;
	struct FILE_INFO64 info;
	unsigned char data[1025];

	reset_empty_root();
	memset(&fh, 0xa5, sizeof(fh)); saved = fh;
	CHECK64(fd64_open_checked(&fh, "NEW.TXT", 0) == -2);
	CHECK64(memcmp(&fh, &saved, sizeof(fh)) == 0);
	fail_read_lba64 = fd64_data_lba;
	CHECK64(fd64_open_checked(&fh, "NEW.TXT", 7) == -5);
	CHECK64(sectors[fd64_data_lba][0] == 0 && flush_calls == 0);
	fail_read_lba64 = UINT32_MAX;
	CHECK64(fd64_open_checked(&fh, "NEW.TXT", 4 | FD64_OPEN_EXCL) == -22);
	CHECK64(fd64_open_checked(&fh, "NEW.TXT", 5 | FD64_OPEN_EXCL) == 0);
	memset(data, 'x', sizeof(data));
	CHECK64(fd64_write(&fh, data, 1024) == 1024);
	CHECK64(fd64_stat_checked(NULL, "NEW.TXT", &info) == 0 && info.size64 == 1024);
	CHECK64(info.identity64 == ((uint64_t) fh.dir.cluster << 32 | fh.dir.offset));
	CHECK64(fd64_seek_checked(&fh, 0, 0) == 0);
	fail_read_lba64 = fd64_data_lba + 2;
	CHECK64(fd64_read_checked(&fh, data, 1024) == -5 && fh.pos == 512);
	fail_read_lba64 = UINT32_MAX;
	CHECK64(fd64_seek_checked(&fh, 0, 0) == 0);
	CHECK64(fd64_read_checked(&fh, data, sizeof(data)) == 1024);
	CHECK64(fd64_read_checked(&fh, data, 1) == 0);
	CHECK64(fd64_stat_checked(NULL, "/", &info) == 0 && (info.flags64 & FILE_DIRECTORY64));
	CHECK64(info.identity64 == 0);
	CHECK64(fd64_open_checked(&saved, "/", 7) == -21);
	CHECK64(fd64_open_checked(&saved, "/", 5 | FD64_OPEN_EXCL) == -17);
	/* A long spelling must not match a truncated 8.3 candidate and truncate it. */
	CHECK64(fd64_stat_checked(NULL, "NEW.TXT.EXTRA", &info) == -2);
	CHECK64(fd64_open_checked(&saved, "NEW.TXT.EXTRA", 7) == 0);
	CHECK64(fd64_stat_checked(NULL, "NEW.TXT.EXTRA", &info) == 0 && info.size64 == 0);
	CHECK64(fd64_stat_checked(NULL, "NEW.TXT", &info) == 0 && info.size64 == 1024);
	struct FDINFO64 *entry = fd64_dir_at(&fh.dir, CACHE64_WRITE_META);

	/* EXCL reports an existing name before its directory/read-only state. */
	saved = fh;
	CHECK64(fd64_open_checked(&fh, "NEW.TXT", 5 | FD64_OPEN_EXCL) == -17);
	CHECK64(memcmp(&fh, &saved, sizeof(fh)) == 0 && entry->size == 1024);
	entry->type |= 1;
	CHECK64(fd64_open_checked(&saved, "NEW.TXT", 7) == -13 && entry->size == 1024);
	CHECK64(fd64_open_checked(&saved, "NEW.TXT", 0) == 0);
	entry->type &= (uint8_t) ~1;
	fd64_read_only = 1;
	CHECK64(fd64_open_checked(&saved, "NEW.TXT", 7) == -13 && entry->size == 1024);
	CHECK64(fd64_stat_checked(NULL, "NEW.TXT", &info) == 0 &&
		(info.flags64 & FILE_VOLUME_READONLY64));
	fd64_read_only = 0;
	/* A full directory whose FAT link is corrupt must not be reported absent. */
	reset_volume(); fat_set(2, 2);
	CHECK64(fd64_open_checked(&saved, "ABSENT", 7) == -5 && flush_calls == 0);
	return 0;
}

/* Handles naming one file share its directory entry, never stale copies. */
static int test_shared_entry_reload64(void)
{
	struct FDHANDLE64 a, b, other;
	unsigned char data[1024];
	unsigned char got[512];

	reset_empty_root();
	CHECK64(fd64_open_checked(&a, "SHARE.TXT", 5) == 0);
	CHECK64(fd64_open_checked(&b, "SHARE.TXT", 0) == 0);
	memset(data, 'a', sizeof(data));
	CHECK64(fd64_write_checked(&a, data, sizeof(data)) == 1024);
	/* B opened before the first cluster existed and still reads A's bytes. */
	CHECK64(fd64_read_checked(&b, got, 512) == 512 && got[0] == 'a');
	/* Shrink, let another file take the freed cluster, then regrow A to the
	 * same size and first cluster: B's cached cursor names OTHER's cluster.
	 */
	CHECK64(fd64_truncate(&a, 512) == 0);
	CHECK64(fd64_open_checked(&other, "OTHER.TXT", 5) == 0);
	memset(data, 'o', 512);
	CHECK64(fd64_write_checked(&other, data, 512) == 512);
	memset(data, 'b', 512);
	CHECK64(fd64_seek_checked(&a, 512, 0) == 512);
	CHECK64(fd64_write_checked(&a, data, 512) == 512);
	CHECK64(fd64_read_checked(&b, got, 512) == 512);
	CHECK64(got[0] == 'b' && got[511] == 'b');
	/* A shrink below B's cursor clamps it instead of following freed clusters. */
	CHECK64(fd64_truncate(&a, 0) == 0);
	CHECK64(fd64_read_checked(&b, got, 1) == 0 && b.pos == 0);
	CHECK64(fd64_seek_checked(&b, 0, 1) == 0);
	CHECK64(fd64_seek_checked(&b, 1, 0) == -95 && b.pos == 0);
	CHECK64(fd64_seek_checked(&b, -1, 1) == -22 && fd64_seek_checked(&b, 0, 3) == -22);
	return 0;
}

/* ftruncate keeps the cursor, zero-fills growth and rolls back failed growth. */
static int test_truncate_checked64(void)
{
	struct FDHANDLE64 fh;
	struct FDINFO64 *entry;
	unsigned char data[1400];
	uint32_t i;

	reset_empty_root();
	CHECK64(fd64_open_checked(&fh, "GROW.TXT", 5) == 0);
	entry = fd64_dir_at(&fh.dir, CACHE64_WRITE_META);
	memset(data, 'x', 700);
	CHECK64(fd64_write_checked(&fh, data, 700) == 700);
	CHECK64(fd64_info_cluster(entry) == 3 && fat_get(3) == 4);
	CHECK64(fd64_seek_checked(&fh, 600, 0) == 600);
	CHECK64(fd64_truncate_checked(&fh, -1) == -22);
	CHECK64(fd64_truncate_checked(&fh, (int64_t) UINT32_MAX + 1) == -27);
	CHECK64(fh.pos == 600 && entry->size == 700);
	/* Shrink frees the tail and clamps a cursor beyond the new EOF. */
	CHECK64(fd64_truncate_checked(&fh, 100) == 0);
	CHECK64(entry->size == 100 && fh.pos == 100);
	CHECK64(fat_get(3) == FD64_FAT_LAST && fat_get(4) == 0);
	CHECK64(fd64_read_checked(&fh, data, 1) == 0);
	/* Growth overwrites stale bytes past the old EOF and keeps the cursor. */
	CHECK64(fd64_truncate_checked(&fh, 1300) == 0);
	CHECK64(entry->size == 1300 && fh.pos == 100);
	CHECK64(fd64_seek_checked(&fh, 0, 0) == 0);
	CHECK64(fd64_read_checked(&fh, data, sizeof(data)) == 1300);
	for (i = 0; i < 1300; i++) {
		CHECK64(data[i] == (i < 100 ? 'x' : 0));
	}
	CHECK64(fd64_seek_checked(&fh, 50, 0) == 50);
	CHECK64(fd64_truncate_checked(&fh, 1300) == 0 && fh.pos == 50);
	/* A full FAT is ENOSPC without growth. */
	for (i = 3; i <= TEST_MAX_CLUSTER; i++) {
		if (fat_get(i) == 0) { fat_set(i, FD64_FAT_LAST); }
	}
	CHECK64(fd64_truncate_checked(&fh, 1300 + 512) == -28);
	CHECK64(entry->size == 1300 && fh.pos == 50 && fd64_read_only == 0);
	/* One free cluster for a two-cluster growth: the zeroed prefix is undone. */
	fat_set(TEST_MAX_CLUSTER, 0);
	CHECK64(fd64_truncate_checked(&fh, 1300 + 1024) == -28);
	CHECK64(entry->size == 1300 && fh.pos == 50 && fd64_read_only == 0);
	CHECK64(fat_get(TEST_MAX_CLUSTER) == 0);
	CHECK64(fd64_read_checked(&fh, data, sizeof(data)) == 1250);
	fd64_read_only = 1;
	CHECK64(fd64_truncate_checked(&fh, 0) == -30 && entry->size == 1300);
	fd64_read_only = 0;
	fh.dir.cluster = 0;
	CHECK64(fd64_truncate_checked(&fh, 0) == -22);
	return 0;
}

/* fsync writes back the whole cache, then flushes the device; never seals. */
static int test_fsync_checked64(void)
{
	struct FDHANDLE64 fh;
	struct FDINFO64 *entry;
	uint32_t flushes;

	reset_empty_root();
	CHECK64(fd64_open_checked(&fh, "SYNC.TXT", 5) == 0);
	CHECK64(fd64_write_checked(&fh, "data", 4) == 4);
	flushes = flush_calls;
	CHECK64(fd64_fsync_checked(&fh) == 0 && device_flush_calls64 == 1);
	/* All three ordered writeback ranges precede the device flush. */
	CHECK64(flushes_at_device64 == flushes + 3 && flush_calls == flushes + 3);
	CHECK64(fd64_fsync_checked(NULL) == 0 && device_flush_calls64 == 2);
	device_flush_status64 = -5;
	CHECK64(fd64_fsync_checked(&fh) == -5 && fd64_read_only == 0);
	device_flush_status64 = 0;
	/* One failed pass retries; a repeated failure skips the device flush. */
	fail_flush64 = 1;
	CHECK64(fd64_fsync_checked(&fh) == 0 && device_flush_calls64 == 4);
	fail_flush64 = 2;
	CHECK64(fd64_fsync_checked(NULL) == -5 && device_flush_calls64 == 4);
	CHECK64(fd64_read_only == 1);
	/* A sealed or read-only volume with nothing dirty still syncs. */
	CHECK64(fd64_fsync_checked(&fh) == 0 && device_flush_calls64 == 5);
	fd64_read_only = 0;
	/* A vanished entry fails before any writeback. */
	entry = fd64_dir_at(&fh.dir, CACHE64_WRITE_META);
	entry->name[0] = 0xe5;
	flushes = flush_calls;
	CHECK64(fd64_fsync_checked(&fh) == -5);
	CHECK64(flush_calls == flushes && device_flush_calls64 == 5);
	fh.dir.cluster = 0;
	CHECK64(fd64_fsync_checked(&fh) == -22);
	return 0;
}

/* The FAT root as "/": real lookups, ENOTDIR, ENOTSUP below a FAT
 * subdirectory, name limits and node-pool exhaustion with full release.
 */
static int test_vfs_fat_root64(void)
{
	struct FDHANDLE64 file, sub;
	struct VFS_NODE64 *root, *node, *held[FAT_NODES64];
	char name[FD64_NAME_MAX + 2];
	uint32_t i;

	reset_empty_root();
	CHECK64(fd64_open_checked(&file, "Data.txt", 5) == 0);
	CHECK64(fd64_open_checked(&sub, "SUB", 5) == 0);
	fd64_dir_at(&sub.dir, CACHE64_WRITE_META)->type = 0x10;
	CHECK64(vfs_root64() == NULL);
	CHECK64(vfs_fat_mount64("/") == 0);
	CHECK64(vfs_fat_mount64("/") == -16);
	root = vfs_root64();
	CHECK64(root != NULL && root->identity == 1 && root->type == VFS_NODE_DIR64);
	/* FAT names match case-insensitively; identity is the entry slot. */
	CHECK64(vfs_walk64(root, root, "/DATA.TXT", &node) == 0);
	CHECK64(node->type == VFS_NODE_FILE64 && node->identity ==
		(((uint64_t) file.dir.cluster << 32) | file.dir.offset));
	CHECK64(node->identity != 1 && node->references == 1);
	vfs_node_put64(node);
	CHECK64(vfs_walk64(root, root, "./sub/", &node) == 0 && node->type == VFS_NODE_DIR64);
	CHECK64(node->identity == (((uint64_t) sub.dir.cluster << 32) | sub.dir.offset));
	vfs_node_put64(node);
	CHECK64(vfs_walk64(root, root, "/..", &node) == 0 && node == root);
	vfs_node_put64(node);
	CHECK64(vfs_walk64(root, root, "data.txt/", &node) == -20);
	CHECK64(vfs_walk64(root, root, "/sub/x", &node) == -95);
	CHECK64(vfs_walk64(root, root, "/sub/..", &node) == 0 && node == root);
	vfs_node_put64(node);
	CHECK64(vfs_walk64(root, root, "/missing", &node) == -2);
	CHECK64(vfs_walk64(root, root, "/bad:name", &node) == -22);
	memset(name, 'n', sizeof(name));
	name[FD64_NAME_MAX - 1] = '\0';
	CHECK64(vfs_walk64(root, root, name, &node) == -22);
	name[FD64_NAME_MAX - 1] = 'n';
	name[FD64_NAME_MAX] = '\0';
	CHECK64(vfs_walk64(root, root, name, &node) == -36);
	/* Exhaust the node pool, then prove every slot came back. */
	for (i = 0; i < FAT_NODES64; i++) {
		CHECK64(vfs_walk64(root, root, "data.txt", &held[i]) == 0);
	}
	CHECK64(vfs_walk64(root, root, "data.txt", &node) == -23);
	for (i = 0; i < FAT_NODES64; i++) { vfs_node_put64(held[i]); }
	for (i = 0; i < FAT_NODES64; i++) { CHECK64(fat_nodes64[i].node.references == 0); }
	CHECK64(root->references == 3 && irq_depth64 == 0 && mutex_depth == 0);
	vfs_node_put64(root);
	return 0;
}

/* vfs_open_path64() into a scratch OFD, exposing its FAT handle. */
static int open_path64(struct FDHANDLE64 *fh, const char *path, unsigned int flags)
{
	struct UNIX_FILE64 file = {.handle = *fh};
	int status = vfs_open_path64(NULL, &file, path, flags);

	*fh = file.handle;
	return file.node == NULL && file.ops == NULL ? status : -1000;
}

/* UNIX open/stat paths over the mounted FAT root (after the mount test). */
static int test_vfs_fat_paths64(void)
{
	const unsigned int create = FILE_WRITING64 | FILE_CREATE64;
	struct FDHANDLE64 fh, sub, untouched;
	struct FILE_INFO64 info;
	char name[FD64_NAME_MAX + 2] = "/";
	uint32_t i;

	reset_empty_root();
	CHECK64(fd64_open_checked(&sub, "SUB", 5) == 0);
	fd64_dir_at(&sub.dir, CACHE64_WRITE_META)->type = 0x10;
	/* Any spelling of a root name reaches the same FAT entry. */
	CHECK64(open_path64(&fh, "./new.txt", create) == 0);
	CHECK64(fd64_write_checked(&fh, "abc", 3) == 3);
	CHECK64(open_path64(&fh, "//new.txt", 0) == 0 && fh.info.size == 3);
	CHECK64(open_path64(&fh, "/NEW.TXT", create | FD64_OPEN_EXCL) == -17);
	CHECK64(open_path64(&fh, "new.txt", FILE_WRITING64 | FILE_TRUNCATE64) == 0);
	CHECK64(fh.info.size == 0);
	/* Directories, by name or by a path without a plain last name. */
	memset(&untouched, 0x5a, sizeof(untouched));
	fh = untouched;
	CHECK64(open_path64(&fh, "/", 0) == -21);
	CHECK64(open_path64(&fh, ".", create) == -21);
	CHECK64(open_path64(&fh, "/", create | FD64_OPEN_EXCL) == -17);
	CHECK64(open_path64(&fh, "sub", 0) == -21);
	CHECK64(open_path64(&fh, "sub/", 0) == -21);
	CHECK64(open_path64(&fh, "missing/", create) == -21);
	CHECK64(open_path64(&fh, "missing/", 0) == -2);
	CHECK64(open_path64(&fh, "new.txt/", 0) == -20);
	CHECK64(open_path64(&fh, "new.txt/x", create) == -20);
	CHECK64(open_path64(&fh, "sub/x", create) == -95);
	/* FAT nodes are root entries, so ".." of one is the root. */
	CHECK64(open_path64(&fh, "sub/../new.txt", 0) == 0 && fh.info.size == 0);
	fh = untouched;
	CHECK64(open_path64(&fh, "/missing", 0) == -2);
	CHECK64(open_path64(&fh, "/bad\xff", create) == -84);
	memset(name + 1, 'n', FD64_NAME_MAX);
	name[FD64_NAME_MAX + 1] = '\0';
	CHECK64(open_path64(&fh, name, create) == -36);
	CHECK64(memcmp(&fh, &untouched, sizeof(fh)) == 0);
	/* STAT resolves the same way; the root has identity 0. */
	CHECK64(vfs_stat_path64(NULL, "/", &info, NULL) == 0);
	CHECK64(info.flags64 == FILE_DIRECTORY64 && info.identity64 == 0);
	CHECK64(vfs_stat_path64(NULL, "sub/..", &info, NULL) == 0 && info.identity64 == 0);
	CHECK64(vfs_stat_path64(NULL, "./sub/", &info, NULL) == 0 && (info.flags64 & FILE_DIRECTORY64));
	CHECK64(info.identity64 == (((uint64_t) sub.dir.cluster << 32) | sub.dir.offset));
	CHECK64(open_path64(&fh, "new.txt", FILE_WRITING64) == 0);
	CHECK64(fd64_write_checked(&fh, "wxyz", 4) == 4);
	CHECK64(vfs_stat_path64(NULL, "/new.txt", &info, NULL) == 0 && info.size64 == 4);
	CHECK64(info.flags64 == 0 && info.identity64 ==
		(((uint64_t) fh.dir.cluster << 32) | fh.dir.offset));
	memset(&info, 0x5a, sizeof(info));
	CHECK64(vfs_stat_path64(NULL, "new.txt/", &info, NULL) == -20);
	CHECK64(vfs_stat_path64(NULL, "/missing", &info, NULL) == -2);
	/* FAT is root's: others read and run it. */
	{
		struct UNIX_FILE64 file = {.references = 1, .flags = PROCESS_FILE_READ64};
		const unsigned int create = FILE_WRITING64 | FILE_CREATE64;

		become64(501, 501, 0);
		CHECK64(vfs_open_path64(NULL, &file, "/new.txt", FD64_OPEN_EXEC64) == 0);
		CHECK64(vfs_open_path64(NULL, &file, "/new.txt", FILE_WRITING64) == -13);
		CHECK64(vfs_open_path64(NULL, &file, "/other.txt", create) == -13);
		CHECK64(vfs_open_path64(NULL, &file, "/other.txt", FILE_WRITING64) == -2);
		become64(0, 0, 0);
		CHECK64(vfs_stat_path64(NULL, "/other.txt", &info, NULL) == -2);
	}
	CHECK64(((uint8_t *) &info)[0] == 0x5a);
	for (i = 0; i < FAT_NODES64; i++) { CHECK64(fat_nodes64[i].node.references == 0); }
	CHECK64(fat_root64.node.references == 2 && irq_depth64 == 0 && mutex_depth == 0);
	return 0;
}

int main(void)
{
	int status;

	status = test_vfs_fat_root64();
	if (status != 0) { return status; }
	status = test_vfs_fat_paths64();
	if (status != 0) { return status; }

	status = test_fsync_checked64();
	if (status != 0) { return status; }

	status = test_truncate_checked64();
	if (status != 0) { return status; }

	status = test_shared_entry_reload64();
	if (status != 0) { return status; }

	status = test_checked_io64();
	if (status != 0) { return status; }
	status = test_name_policy();
	if (status != 0) {
		return status;
	}
	status = test_unicode_names64();
	if (status != 0) {
		return status;
	}
	status = test_file_size_and_seek_bounds();
	if (status != 0) {
		return status;
	}

	status = test_zero_failure_rollback();
	if (status != 0) {
		return status;
	}
	status = test_entry_failure_rollback();
	if (status != 0) {
		return status;
	}
	status = test_success_and_read_only();
	if (status != 0) {
		return status;
	}
	status = test_write_allocation_rollback();
	if (status != 0) {
		return status;
	}
	status = test_truncate_detaches_before_free();
	if (status != 0) {
		return status;
	}
	return mutex_depth == 0 ? 0 : __LINE__;
}
