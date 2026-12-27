/* MC146818-compatible real-time clock, read once at boot. */
#include <arch/x86_boot64.h>
#include <asmfunc64.h>
#include <kstring64.h>
#include <rtc64.h>
#include <timer64.h>

#define RTC_INDEX 0x70
#define RTC_DATA 0x71
#define RTC_STATUS_A 0x0a
#define RTC_STATUS_B 0x0b
#define RTC_UPDATING 0x80
#define RTC_24_HOURS 0x02
#define RTC_BINARY 0x04
#define RTC_PM 0x80
#define RTC_FIELDS 6

static uint8_t read64(uint8_t index)
{
	io_out8(RTC_INDEX, index);
	return io_in8(RTC_DATA);
}

/* NOTE: years are 2000-2099; the century register's place varies by board. */
static int64_t decode64(const uint8_t *raw, uint8_t mode)
{
	static const uint16_t before[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
	static const uint8_t lowest[RTC_FIELDS] = {0, 0, 0, 1, 1, 0};
	static const uint8_t highest[RTC_FIELDS] = {59, 59, 23, 31, 12, 99};
	uint32_t field[RTC_FIELDS];
	int64_t days;

	for (unsigned int i = 0; i < RTC_FIELDS; i++) {
		uint8_t value = i == 2 && !(mode & RTC_24_HOURS) ? raw[i] & ~RTC_PM : raw[i];

		field[i] = mode & RTC_BINARY ? value : (value >> 4) * 10U + (value & 15U);
	}
	if (!(mode & RTC_24_HOURS)) {
		field[2] = field[2] % 12 + (raw[2] & RTC_PM ? 12 : 0);
	}
	for (unsigned int i = 0; i < RTC_FIELDS; i++) {
		if (field[i] < lowest[i] || field[i] > highest[i]) { return 0; }
	}
	/* 10957 days from 1970 to 2000; every fourth year from there is a leap one. */
	days = 10957 + field[5] * 365 + (field[5] + 3) / 4 + before[field[4] - 1] + field[3] - 1;
	if (field[5] % 4 == 0 && field[4] > 2) { days++; }
	return ((days * 24 + field[2]) * 60 + field[1]) * 60 + field[0];
}

int64_t rtc64_seconds(void)
{
	static const uint8_t index[RTC_FIELDS] = {0, 2, 4, 7, 8, 9};
	uint8_t raw[2][RTC_FIELDS];
	uint64_t deadline = poll_deadline64(100);
	int64_t seconds = 0;
	unsigned int same = 0;

	/* Two equal readings outside an update did not catch the clock halfway. */
	for (unsigned int turn = 0; same < 2 && !poll_deadline_expired64(deadline); turn ^= 1) {
		if (read64(RTC_STATUS_A) & RTC_UPDATING) { same = 0; continue; }
		for (unsigned int i = 0; i < RTC_FIELDS; i++) { raw[turn][i] = read64(index[i]); }
		same = same != 0 && memcmp(raw[0], raw[1], RTC_FIELDS) == 0 ? 2 : 1;
	}
	if (same == 2) { seconds = decode64(raw[0], read64(RTC_STATUS_B)); }
	if (seconds == 0) {
		x86_boot_log64("RTC64: no valid time, status A/B=");
		x86_boot_log_uint64((uint64_t) read64(RTC_STATUS_A) << 8 | read64(RTC_STATUS_B));
		x86_boot_log64("\n");
	}
	return seconds;
}
