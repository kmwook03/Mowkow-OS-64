#ifndef MOWKOW64_UNIX_WAIT64_H
#define MOWKOW64_UNIX_WAIT64_H

#include <stdint.h>
#include <uapi/unix64.h>

#define UNIX_TICK_NS64 10000000ULL

/* Private futex keys are (mm, aligned user address). Task context only;
 * wait retains an mm lease until its scheduler continuation has resumed.
 */
int unix_futex_wait64(uintptr_t address, int32_t expected, uintptr_t timeout);
int unix_futex_wake64(uintptr_t address);
/* clock is UNIX64_CLOCK_*. */
int unix_clock_get64(uintptr_t output, uint64_t clock);
/* Once at boot: UTC seconds since 1970 at tick 0. Without a call wall time
 * starts at 1970.
 */
void unix_clock_start64(int64_t seconds);
/* Wall time for file times. IRQ-safe. */
int64_t unix_seconds64(void);
/* Both platforms call once per 100-Hz IRQ, before scheduler selection. */
void unix_wait_tick64(uint64_t ticks);
/* The latest such tick; IRQ-safe. */
uint64_t unix_ticks64(void);

/* Ticks covering a relative time, rounded up, or -EINVAL. */
static inline int unix_time_ticks64(const struct UNIX_TIMESPEC64 *time, uint64_t *ticks)
{
	if (time->seconds < 0 || time->nanoseconds < 0 || time->nanoseconds >= 1000000000 ||
		(uint64_t) time->seconds > ((uint64_t) INT64_MAX - 101) / 100) { return -22; }
	*ticks = (uint64_t) time->seconds * 100 +
		((uint64_t) time->nanoseconds + UNIX_TICK_NS64 - 1) / UNIX_TICK_NS64;
	return 0;
}

#endif
