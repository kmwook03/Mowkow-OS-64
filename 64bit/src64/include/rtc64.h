#ifndef MOWKOW64_RTC64_H
#define MOWKOW64_RTC64_H

#include <stdint.h>

/* The PC's battery clock, taken as UTC: seconds since 1970, or 0 with a boot
 * log line if it cannot be read. Busy-waits up to 100 ms; for boot only.
 */
int64_t rtc64_seconds(void);

#endif
