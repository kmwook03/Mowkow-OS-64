/* The virt entry stays in the physical mapping with interrupts masked.
 * No device or exception handler is available at this point.
 */
#include <arch/arch64.h>

void arch64_panic_blink(int code)
{
	(void) code;
	for (;;) { arch64_halt(); }
}

void aarch64_main(void)
{
	for (;;) { arch64_halt(); }
}
