#include <arch/arch64.h>
#include <arch/aarch64_boot64.h>
#include <arch/aarch64_cache64.h>
#include <arch/platform64.h>
#include <arch/user_context64.h>
#include <arch/exception_frame64.h>
#include <kstring64.h>
#include <process64.h>
#include <mtask64.h>

void platform_user_capture64(struct USER_CONTEXT64 *context,
	const void *frame, const void *fp, int zero_result)
{
	(void) fp;
	memset(context, 0, sizeof(*context));
	struct ARCH64_EXCEPTION_FRAME saved = *(const struct ARCH64_EXCEPTION_FRAME *) frame;

	if (zero_result) { saved.x[0] = 0; }
	memcpy(context->frame, &saved, sizeof(saved));
	__asm__ volatile ("mrs %0, tpidr_el0\n\tmrs %1, tpidrro_el0"
		: "=r" (context->tls), "=r" (context->readonly_tls));
}

uint64_t platform_irq_save64(void)
{
	return arch64_irq_save();
}

void platform_irq_restore64(uint64_t state)
{
	arch64_irq_restore(state);
}

void platform_irq_disable64(void)
{
	arch64_irq_disable();
}

void platform_irq_enable64(void)
{
	arch64_irq_enable();
}

void platform_halt64(void)
{
	arch64_halt();
}

void platform_halt_with_irq64(void)
{
	arch64_halt_with_irq();
}

void platform_wait_for_interrupt64(void)
{
	arch64_halt_with_irq();
}

int platform_poweroff64(void)
{
	register uint64_t function __asm__("x0") = 0x84000008U;

	/* Pi 5 firmware provides PSCI through the EL3 SMC conduit. SYSTEM_OFF
	 * does not return on success; firmware owns PMIC/EEPROM halt policy.
	 */
	__asm__ volatile ("dsb sy\n\tsmc #0"
		: "+r" (function)
		:
		: "x1", "x2", "x3", "x4", "x5", "x6", "x7", "x8", "x9",
		  "x10", "x11", "x12", "x13", "x14", "x15", "x16", "x17",
		  "memory", "cc");
	return -5;
}

int platform_task_context_init64(struct CONTEXT64 *context,
	void (*entry)(void), uintptr_t stack_base, size_t stack_size)
{
	if (context == NULL) {
		return -1;
	}
	context->stack_pointer = arch64_task_frame_init(entry, stack_base,
		stack_size);
	return context->stack_pointer != 0 ? 0 : -1;
}

int platform_task_sleep_current64(struct TASK64 *task)
{
	if (task == NULL) {
		return 0;
	}
	while (task->flags == TASK64_FLAGS_SLEEP_PENDING) {
		platform_halt_with_irq64();
	}
	platform_irq_disable64();
	return 1;
}

void platform_process_stack64(uintptr_t top)
{
	/* SP_EL1 is selected by the entry/exception assembly, not from C. */
	(void) top;
}

void platform_task_switch64(struct CONTEXT64 *old_context,
	struct CONTEXT64 *new_context)
{
	/* AArch64 switches frames while returning from the timer exception. */
	(void) old_context;
	(void) new_context;
}

void platform_framebuffer_flush64(uintptr_t address, size_t bytes)
{
	(void) a64_cache_walk64(address, bytes, A64_CACHE_CLEAN64);
}

void platform_user_tls64(uintptr_t pointer)
{
	__asm__ volatile ("msr tpidr_el0, %0\n\tmsr tpidrro_el0, xzr\n\tisb"
		:: "r" (pointer) : "memory");
}

void platform_framebuffer_sync64(void)
{
	__asm__ volatile ("dsb sy" ::: "memory");
}

void arch64_irq_disable(void)
{
	__asm__ volatile ("msr daifset, #2" ::: "memory");
}

void arch64_irq_enable(void)
{
	__asm__ volatile ("msr daifclr, #2" ::: "memory");
}

uint64_t arch64_irq_save(void)
{
	uint64_t state;

	__asm__ volatile ("mrs %0, daif\n\tmsr daifset, #2" : "=r" (state) :: "memory");
	return state;
}

void arch64_irq_restore(uint64_t state)
{
	__asm__ volatile ("msr daif, %0" :: "r" (state) : "memory");
}

void arch64_halt(void)
{
	__asm__ volatile ("wfi");
}

void arch64_halt_with_irq(void)
{
	__asm__ volatile ("msr daifclr, #2\n\twfi" ::: "memory");
}

uint64_t aarch64_boot_counter64(void)
{
	uint64_t value;

	__asm__ volatile ("isb\n\tmrs %0, cntpct_el0" : "=r" (value));
	return value;
}

uint64_t platform_counter64(void)
{
	return aarch64_boot_counter64();
}

uint64_t aarch64_boot_frequency64(void)
{
	uint64_t frequency;

	__asm__ volatile ("mrs %0, cntfrq_el0" : "=r" (frequency));
	return frequency;
}

void aarch64_boot_relax64(void)
{
	__asm__ volatile ("yield");
}

void platform_user_restore_tls64(const struct USER_CONTEXT64 *context)
{
	uint64_t irq = platform_irq_save64();

	platform_user_tls64(context->tls);
	task_now64()->context.thread_pointer = context->tls;
	task_now64()->context.readonly_thread_pointer = context->readonly_tls;
	__asm__ volatile ("msr tpidrro_el0, %0" :: "r" (context->readonly_tls) : "memory");
	platform_irq_restore64(irq);
}
