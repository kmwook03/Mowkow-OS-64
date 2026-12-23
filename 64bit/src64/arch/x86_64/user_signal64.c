#include <arch/user_context64.h>
#include <kstring64.h>
#include <process64.h>
#include <user_access64.h>
#include <interrupt64.h>

int platform_user_signal_enter64(struct USER_CONTEXT64 *context, void *native, void *fp,
	unsigned int number, uintptr_t handler, uintptr_t restorer, uintptr_t *return_sp, int zero_result)
{
	struct INTERRUPT_FRAME64 *frame = native;
	uintptr_t stack, interrupted = frame->rip;

	/* Preserve the ABI red zone and the handler's call-entry alignment. */
	if ((frame->cs & 3) != 3 || frame->rsp < 144) { return -14; }
	stack = ((frame->rsp - 128) & ~(uintptr_t) 15) - 8;
	if (copy_to_user64((void *) stack, &restorer, sizeof(restorer)) != 0) { return -14; }
	platform_user_capture64(context, frame, fp, zero_result);
	frame->rip = handler; frame->rsp = stack; frame->rdi = number;
	/* The ABI's direction flag, whatever the interrupted code used. */
	frame->rflags &= ~0x400ULL;
	frame->rsi = interrupted;
	frame->rdx = frame->rax = 0;
	*return_sp = stack + 8;
	return 0;
}

void platform_user_start64(struct USER_CONTEXT64 *context, uintptr_t entry,
	uintptr_t stack, uintptr_t tls, uintptr_t argument)
{
	struct INTERRUPT_FRAME64 *frame = (struct INTERRUPT_FRAME64 *) context->frame;

	/* The slot of a return address, which nobody may use. */
	frame->rip = entry; frame->rsp = stack - 8; frame->rdi = argument;
	frame->rbp = 0;
	frame->rflags &= ~0x400ULL;
	context->tls = tls;
}

int platform_user_signal_restore64(const struct USER_CONTEXT64 *context,
	void *native, void *fp, uintptr_t return_sp)
{
	struct INTERRUPT_FRAME64 *frame = native;

	if ((frame->cs & 3) != 3 || frame->rsp != return_sp) { return -22; }
	/* All privilege, PC, flags and FP state originate in a kernel snapshot.
	 * Userspace provides no selectors, MSRs or FXSAVE control bits.
	 */
	memcpy(frame, context->frame, sizeof(*frame));
	memcpy(fp, context->fp, sizeof(context->fp));
	platform_user_restore_tls64(context);
	return 0;
}

uintptr_t platform_user_stack64(const void *native)
{
	return ((const struct INTERRUPT_FRAME64 *) native)->rsp;
}

void platform_user_restart64(void *native, uint64_t number, uint64_t argument)
{
	struct INTERRUPT_FRAME64 *frame = native;

	/* Back over the two-byte int 0x80, whose result replaced the number. */
	(void) argument;
	frame->rip -= 2;
	frame->rax = number;
}

int platform_user_mode64(const void *native)
{
	const struct INTERRUPT_FRAME64 *frame = native;

	return (frame->cs & 3) == 3;
}
