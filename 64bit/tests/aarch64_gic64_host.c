/* Separate register files catch accidental use of a fixed CPU-interface offset. */
#include <assert.h>
#include <arch/arch64.h>
#include <arch/aarch64_boot64.h>

static uint32_t cpu64[1024], dist64[1024];
static unsigned int interrupts64;

uintptr_t arch64_timer_handle_irq(uintptr_t frame)
{
	assert(cpu64[4] == 0);
	interrupts64++;
	return frame + 16;
}

int main(void)
{
	dist64[1] = 8;
	dist64[0x80 / 4] = UINT32_MAX;
	dist64[0xc04 / 4] = UINT32_MAX;
	aarch64_gic_init64((uintptr_t) dist64, (uintptr_t) cpu64, GIC_GROUP0_64);
	assert(dist64[0] == 1 && cpu64[0] == 1 && cpu64[1] == 0xf0);
	assert(dist64[0x80 / 4] == 0xbfffffff && dist64[0x100 / 4] == 0x40000000);
	assert(dist64[0xc04 / 4] == 0xcfffffff);
	assert(((uint8_t *) dist64)[0x400 + 30] == 0x80);
	assert(dist64[0x180 / 4 + 8] == UINT32_MAX && !dist64[0x180 / 4 + 9]);
	cpu64[3] = 1023;
	assert(arch64_irq_dispatch(16) == 16 && !cpu64[4] && !interrupts64);
	cpu64[3] = 30;
	assert(arch64_irq_dispatch(16) == 32 && cpu64[4] == 30 && interrupts64 == 1);
	cpu64[3] = 31;
	assert(arch64_irq_dispatch(16) == 16 && cpu64[4] == 31 && interrupts64 == 1);
	aarch64_gic_init64((uintptr_t) dist64, (uintptr_t) cpu64, GIC_GROUP1_64);
	assert(dist64[0x80 / 4] == UINT32_MAX);
	return 0;
}
