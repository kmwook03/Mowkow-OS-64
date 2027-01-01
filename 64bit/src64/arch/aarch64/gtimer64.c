/* EL1 physical generic timer, PPI 30, at 100 Hz. */
#include <arch/arch64.h>
#include <arch/aarch64_boot64.h>
#include <fifo64.h>
#include <stdint.h>
#include <unix_wait64.h>

/* Sole writer is the timer IRQ. Aligned EL1 reads are atomic on this CPU. */
static volatile uint64_t timer_ticks;
static uint32_t timer_interval;
static int timer_debug_output;

static void timer_reload64(void)
{
	__asm__ volatile ("msr cntp_tval_el0, %0" :: "r" ((uint64_t) timer_interval));
}

void arch64_timer_init(struct FIFO64 *fifo)
{
	uint64_t frequency;

	(void) fifo;
	frequency = aarch64_boot_frequency64();
	if (frequency < AARCH64_TIMER_HZ64 || frequency > UINT32_MAX) {
		arch64_dbg_puts("CNTP: invalid CNTFRQ_EL0\n");
		arch64_panic_blink(4);
		return;
	}
	timer_interval = (uint32_t) (frequency / AARCH64_TIMER_HZ64);
	timer_ticks = 0;
	timer_debug_output = 1;
	timer_reload64();
	/* ENABLE=1, IMASK=0. */
	__asm__ volatile ("msr cntp_ctl_el0, %0\n\tisb" :: "r" (1ULL) : "memory");
}

uint32_t aarch64_timer_interval64(void)
{
	return timer_interval;
}

uint32_t aarch64_timer_control64(void)
{
	uint64_t value;

	__asm__ volatile ("mrs %0, cntp_ctl_el0" : "=r" (value));
	return (uint32_t) value;
}

void arch64_timer_set_debug_output(int enabled)
{
	timer_debug_output = enabled != 0;
}

uint64_t arch64_timer_ticks(void)
{
	return timer_ticks;
}

uintptr_t arch64_timer_handle_irq(uintptr_t frame)
{
	/* Move the compare point first so the level interrupt deasserts before EOI. */
	timer_reload64();
	timer_ticks++;
	unix_wait_tick64(timer_ticks);
	frame = arch64_scheduler_tick(frame);
	if (timer_debug_output != 0 && timer_ticks % AARCH64_TIMER_HZ64 == 0) {
		arch64_dbg_puts(arch64_scheduler_healthy() != 0 ? "M" : "?");
	}
	return frame;
}
