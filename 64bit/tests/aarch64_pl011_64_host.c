/* Only counter, CPU and register accesses are simulated. */
#include <assert.h>
#include <string.h>
#define AARCH64_IO_HOST_TEST
#include "../src64/arch/aarch64/virt/pl011_64.c"
#include "../src64/arch/aarch64/poll64.c"

uintptr_t test_pc64;
static uint64_t ticks64, frequency64 = 10;
static unsigned int busy64, reads64, writes64;
static uintptr_t expected64 = 0x09000000;
static char output64[13];

uint64_t arch64_irq_save(void) { return 0; }
void arch64_irq_restore(uint64_t state) { assert(state == 0); }
uint64_t a64_frequency64(void) { return frequency64; }
uint64_t a64_counter64(void) { return ticks64; }
void a64_relax64(void) { ticks64++; }

uint32_t a64_read32_64(uintptr_t address)
{
	assert(address == expected64 + 0x18 && ++reads64 < 30);
	if (!busy64) { return 0; }
	busy64--;
	return 0x20;
}

void a64_write32_64(uintptr_t address, uint32_t value)
{
	assert(address == expected64 && writes64 < sizeof(output64));
	output64[writes64++] = (char) value;
}

int main(void)
{
	struct AARCH64_POLL_RECORD64 record;

	busy64 = 2;
	arch64_dbg_puts("EL1");
	test_pc64 = 0xffffff8040080000ULL;
	expected64 = 0xffffff8009000000ULL;
	arch64_dbg_puts(" high");
	assert(writes64 == 8 && memcmp(output64, "EL1 high", 8) == 0);
	for (const char *s = "한\n"; *s; s++) { arch64_console_putc(*s); }
	assert(writes64 == 13 && !memcmp(output64 + 8, "한\r\n", 5));
	assert(!aarch64_poll_snapshot64(&record, 1, NULL));

	ticks64 = UINT64_MAX - 4;
	busy64 = 100;
	arch64_dbg_puts("timeout");
	assert(ticks64 == 5 && reads64 == 26 && writes64 == 13);
	assert(aarch64_poll_snapshot64(&record, 1, NULL) == 1);
	assert(record.error == -110 && record.value == 0x20);
	assert(record.address == expected64 + 0x18 && !strcmp(record.device, "pl011"));
	assert(!strcmp(record.stage, "tx") && !strcmp(record.register_name, "UARTFR"));
	arch64_dbg_puts("disabled");
	arch64_console_putc('x');
	assert(reads64 == 26);

	failed64 = 0;
	frequency64 = 0;
	arch64_dbg_puts("no counter");
	assert(failed64 && ticks64 == 5 && reads64 == 27);
	return 0;
}
