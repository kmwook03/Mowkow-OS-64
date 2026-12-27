#include <arch/x86_boot64.h>
#include <asmfunc64.h>
#include <assert.h>
#include <rtc64.h>
#include <stddef.h>
#include <timer64.h>

static uint8_t cmos64[128];
static uint8_t selected64;
static int updating64, tear64, torn64, reads64, logs64;

void x86_boot_log64(const char *text) { (void) text; logs64++; }
void x86_boot_log_uint64(uint64_t value) { (void) value; }
uint64_t poll_deadline64(uint32_t milliseconds)
{
	assert(milliseconds == 100);
	reads64 = 0;
	return 9;
}
int poll_deadline_expired64(uint64_t deadline) { assert(deadline == 9); return reads64 > 500; }
void io_out8(uint16_t port, uint8_t value) { assert(port == 0x70); selected64 = value; }

uint8_t io_in8(uint16_t port)
{
	assert(port == 0x71);
	reads64++;
	if (selected64 == 10) { return updating64 > 0 && updating64-- ? 0x80 : 0; }
	/* The clock steps from 58 to 59 seconds behind the first reading. */
	if (tear64 && selected64 == 2 && !torn64) { cmos64[0]++; torn64 = 1; }
	return cmos64[selected64];
}

static int64_t at64(uint8_t mode, uint8_t year, uint8_t month, uint8_t day, uint8_t hour,
	uint8_t minute, uint8_t second)
{
	cmos64[0] = second; cmos64[2] = minute; cmos64[4] = hour;
	cmos64[7] = day; cmos64[8] = month; cmos64[9] = year; cmos64[11] = mode;
	return rtc64_seconds();
}

int main(void)
{
	/* Expected values are those of `date -u +%s`. */
	assert(at64(2, 0x00, 0x01, 0x01, 0, 0, 0) == 946684800);
	assert(at64(2, 0x00, 0x02, 0x29, 0x23, 0x59, 0x59) == 951868799);
	assert(at64(2, 0x00, 0x03, 0x01, 0, 0, 0) == 951868800);
	assert(at64(2, 0x26, 0x12, 0x24, 0x15, 0x30, 0x45) == 1798126245);
	assert(at64(6, 26, 12, 24, 15, 30, 45) == 1798126245);
	assert(at64(0, 0x26, 0x12, 0x24, 0x83, 0x30, 0x45) == 1798126245);
	assert(at64(4, 26, 12, 24, 0x80 | 12, 0, 0) == 1798113600);
	assert(at64(4, 26, 12, 24, 12, 0, 0) == 1798070400);
	assert(at64(2, 0x28, 0x02, 0x29, 0, 0, 0) == 1835395200);
	assert(at64(2, 0x99, 0x12, 0x31, 0x23, 0x59, 0x59) == 4102444799);
	updating64 = 20;
	assert(at64(6, 26, 12, 24, 15, 30, 45) == 1798126245 && updating64 == 0);
	tear64 = 1;
	assert(at64(6, 26, 12, 24, 15, 30, 44) == 1798126245 && torn64 && logs64 == 0);
	/* No clock at all, one stuck in an update, and nonsense. */
	assert(at64(6, 26, 13, 24, 15, 30, 45) == 0 && at64(6, 26, 0, 24, 15, 30, 45) == 0);
	assert(at64(0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff) == 0 && logs64 == 6);
	updating64 = 1 << 30;
	assert(at64(6, 26, 12, 24, 15, 30, 45) == 0 && logs64 == 8);
	return 0;
}
