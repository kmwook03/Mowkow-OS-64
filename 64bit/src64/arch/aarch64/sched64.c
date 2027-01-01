/* AArch64 exception-return adapter for the shared mtask64 scheduler. */
#include <arch/arch64.h>
#include <arch/aarch64_boot64.h>
#include <arch/exception_frame64.h>
#include <memory64.h>
#include <mtask64.h>
#include <process64.h>
#include <stddef.h>
#include <stdint.h>

#define SPSR_EL1H 0x5ULL

static volatile uint64_t main_beats;
static volatile uint64_t worker_beats;
static volatile uint64_t sleep_cycles;
static volatile uint64_t wake_cycles;
static struct TASK64 *worker_task;
static struct TASK64 *fp_task_a_task;
static struct TASK64 *fp_task_b_task;

volatile uint64_t fp_context_a_beats;
volatile uint64_t fp_context_b_beats;
volatile uint64_t fp_context_errors;

extern void fp_context_task_a64(void);
extern void fp_context_task_b64(void);

static void worker_task64(void)
{
	for (;;) {
		worker_beats++;
		if ((worker_beats & 0xffffU) == 0) {
			sleep_cycles++;
			task_sleep64(task_now64());
		}
		__asm__ volatile ("yield");
	}
}

uintptr_t arch64_task_frame_init(void (*entry)(void), uintptr_t stack_base,
	size_t stack_size)
{
	struct ARCH64_EXCEPTION_FRAME *frame;
	uintptr_t stack_top;
	unsigned int i;

	if (entry == NULL || stack_base == 0 || stack_size < sizeof *frame ||
			(stack_base & 0x0fU) != 0 || (stack_size & 0x0fU) != 0 ||
			stack_size > UINTPTR_MAX - stack_base) {
		return 0;
	}
	stack_top = (stack_base + stack_size) & ~(uintptr_t) 0x0f;
	frame = (struct ARCH64_EXCEPTION_FRAME *) (stack_top - sizeof *frame);
	for (i = 0; i < sizeof *frame / sizeof (uint64_t); i++) {
		((uint64_t *) frame)[i] = 0;
	}
	frame->elr = (uintptr_t) entry;
	frame->spsr = SPSR_EL1H;
	return (uintptr_t) frame;
}

static void scheduler_release_task64(struct TASK64 *task, uintptr_t stack)
{
	if (task == NULL) {
		if (stack != 0) {
			(void) memman64_free_4k(&memman64, stack,
				TASK64_STACK_SIZE);
		}
		return;
	}
	/* task_kill64() owns an attached stack.  Before task_set_entry64()
	   succeeds, the caller still owns the raw allocation. */
	if (task->stack_base == 0 && stack != 0) {
		(void) memman64_free_4k(&memman64, stack,
			TASK64_STACK_SIZE);
	}
	(void) task_kill64(task);
}

int arch64_scheduler_init(void)
{
	struct TASK64 *worker = NULL;
	struct TASK64 *fp_task_a = NULL;
	struct TASK64 *fp_task_b = NULL;
	uintptr_t worker_stack = 0;
	uintptr_t fp_stack_a = 0;
	uintptr_t fp_stack_b = 0;
	int status;

	if (task_init64() != 0) {
		return -1;
	}
	main_beats = 0;
	worker_beats = 0;
	sleep_cycles = 0;
	wake_cycles = 0;
	worker_task = NULL;
	fp_task_a_task = NULL;
	fp_task_b_task = NULL;
	fp_context_a_beats = 0;
	fp_context_b_beats = 0;
	fp_context_errors = 0;

	worker = task_alloc64();
	if (worker == NULL) {
		return -2;
	}
	worker_stack = memman64_alloc_4k(&memman64, TASK64_STACK_SIZE);
	if (worker_stack == 0 || task_set_entry64(worker, worker_task64,
			worker_stack, TASK64_STACK_SIZE) != 0 ||
			task_run64(worker, 0, 1) != 0) {
		scheduler_release_task64(worker, worker_stack);
		return -2;
	}
	worker_task = worker;

	fp_task_a = task_alloc64();
	if (fp_task_a == NULL) {
		status = -3;
		goto fail;
	}
	fp_stack_a = memman64_alloc_4k(&memman64, TASK64_STACK_SIZE);
	if (fp_stack_a == 0 || task_set_entry64(fp_task_a,
			fp_context_task_a64, fp_stack_a, TASK64_STACK_SIZE) != 0 ||
			task_run64(fp_task_a, 0, 1) != 0) {
		status = -3;
		goto fail;
	}
	fp_task_b = task_alloc64();
	if (fp_task_b == NULL) {
		status = -3;
		goto fail;
	}
	fp_stack_b = memman64_alloc_4k(&memman64, TASK64_STACK_SIZE);
	if (fp_stack_b == 0 || task_set_entry64(fp_task_b,
			fp_context_task_b64, fp_stack_b, TASK64_STACK_SIZE) != 0 ||
			task_run64(fp_task_b, 0, 1) != 0) {
		status = -3;
		goto fail;
	}
	fp_task_a_task = fp_task_a;
	fp_task_b_task = fp_task_b;
	return 0;

fail:
	fp_context_errors = 1;
	scheduler_release_task64(fp_task_b, fp_stack_b);
	scheduler_release_task64(fp_task_a, fp_stack_a);
	scheduler_release_task64(worker, worker_stack);
	worker_task = NULL;
	fp_task_a_task = NULL;
	fp_task_b_task = NULL;
	return status;
}

int aarch64_desktop_yield64(void)
{
	uint64_t irq = arch64_irq_save();
	/* The desktop and its sessions share level zero. The idle task
	 * lives at a lower priority and must not prevent WFI on virt.
	 */
	int ready = taskctl64.level[0].running > 1;

	if (ready) { arch64_schedule64(); }
	arch64_irq_restore(irq);
	return ready;
}

uintptr_t arch64_scheduler_tick(uintptr_t frame)
{
	struct TASK64 *current;
	struct TASK64 *next;

	current = task_now64();
	if (current == NULL) {
		return frame;
	}
	current->context.stack_pointer = frame;
	__asm__ volatile ("mrs %0, tpidr_el0" : "=r" (current->context.thread_pointer));
	__asm__ volatile ("mrs %0, tpidrro_el0" :
		"=r" (current->context.readonly_thread_pointer));
	next = task_switch_prepare64();
	if (next == NULL || next == current || next->context.stack_pointer == 0) {
		return frame;
	}
	process64_switch_task64(next);
	__asm__ volatile ("msr tpidr_el0, %0" :: "r" (next->context.thread_pointer));
	__asm__ volatile ("msr tpidrro_el0, %0" ::
		"r" (next->context.readonly_thread_pointer));
	return next->context.stack_pointer;
}

void arch64_scheduler_main_beat(void)
{
	uint64_t irq = arch64_irq_save();

	main_beats++;
	if (worker_task != NULL && worker_task->flags == TASK64_FLAGS_ALLOCATED &&
		task_run64(worker_task, 0, 1) == 0) {
		wake_cycles++;
	}
	arch64_irq_restore(irq);
}

int aarch64_scheduler_finish_probe64(void)
{
	uint64_t irq = arch64_irq_save();
	int status = task_kill64(worker_task);

	if (!status) { worker_task = NULL; }
	arch64_irq_restore(irq);
	return status;
}

void aarch64_scheduler_sample64(struct AARCH64_SCHED_SAMPLE64 *sample)
{
	uint64_t irq = arch64_irq_save();

	*sample = (struct AARCH64_SCHED_SAMPLE64) {
		.ticks = arch64_timer_ticks(), .switches = taskctl64.switches,
		.main = main_beats, .worker = worker_beats,
		.fp_a = fp_context_a_beats, .fp_b = fp_context_b_beats
	};
	arch64_irq_restore(irq);
}

int arch64_scheduler_healthy(void)
{
	return taskctl64.switches >= 2 && main_beats != 0 && worker_beats != 0 &&
		sleep_cycles != 0 && wake_cycles != 0;
}

int arch64_fp_context_self_test(void)
{
	if (fp_context_errors != 0) {
		return -1;
	}
	if (fp_task_a_task == NULL || fp_task_b_task == NULL ||
			fp_context_a_beats < 16 || fp_context_b_beats < 16 ||
			fp_task_a_task->switches < 2 || fp_task_b_task->switches < 2) {
		return 0;
	}
	if (task_kill64(fp_task_a_task) != 0 ||
			task_kill64(fp_task_b_task) != 0) {
		return -1;
	}
	fp_task_a_task = NULL;
	fp_task_b_task = NULL;
	return 1;
}
