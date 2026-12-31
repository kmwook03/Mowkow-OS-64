/* UNIX v1 only. Run from the FAT partition of a disposable virt disk.
 * All linked objects use -mgeneral-regs-only, leaving d8 for the probe.
 */
#include "lib.h"

static _Thread_local volatile uint64_t cookie64;
static _Alignas(16) uint64_t area64[2][4] = {{1}, {2}};

static int context64(unsigned int id)
{
	uint64_t tp, control, data;

	__asm__ volatile ("mrs %0, tpidr_el0\n\tmrs %1, fpcr\n\tfmov %2, d8"
		: "=r" (tp), "=r" (control), "=r" (data));
	if (id == 0) { return !tp && !control && !data; }
	return tp == ADDRESS(area64[id - 1]) && area64[id - 1][0] == id &&
		cookie64 == 100 + id &&
		control == (uint64_t) id << 22 && data == 200 + id;
}

int main(int argc, char **argv, char **envp)
{
	char input[4];
	int32_t status = 0;
	int64_t pid;
	unsigned int id;

	if (argc != 2 || !context64(0)) { return 1; }
	if (equal(argv[1], "fault")) {
		/* An unmapped load must kill only this exec'd child. */
		if (put(1, "session: EXEC\n")) { return 2; }
		__asm__ volatile ("ldr xzr, [%0]" :: "r" ((uintptr_t) 0) : "memory");
		return 3;
	}
	if (!equal(argv[1], "1") && !equal(argv[1], "2")) { return 4; }
	id = (unsigned int) (argv[1][0] - '0');
	/* AArch64 local-exec TLS starts after the two-word TCB. */
	if (call(UNIX64_SYS_TCB_SET, ADDRESS(area64[id - 1]), 0, 0, 0)) { return 5; }
	cookie64 = 100 + id;
	__asm__ volatile ("msr fpcr, %0\n\tfmov d8, %1" ::
		"r" ((uint64_t) id << 22), "r" ((uint64_t) 200 + id));
	if (put(1, id == 1 ? "session 1: WAIT\n" : "session 2: WAIT\n")) { return 6; }
	if (call(UNIX64_SYS_READ, 0, ADDRESS(input), sizeof(input), 0) != 2 ||
		input[0] != argv[1][0] || input[1] != '\n' || !context64(id)) { return 7; }
	pid = call(UNIX64_SYS_FORK, 0, 0, 0, 0);
	if (pid == 0) {
		char *args[] = {"session", "fault", NULL};

		if (!context64(id)) { return 8; }
		cookie64 = 0;
		(void) call(UNIX64_SYS_EXECVE, ADDRESS("/boot/session"), ADDRESS(args), ADDRESS(envp), 0);
		return 9;
	}
	if (pid < 0 || call(UNIX64_SYS_WAITPID, (uint64_t) pid, ADDRESS(&status), 0, 0) != pid ||
		status != UNIX64_SIGSEGV || !context64(id)) { return 10; }
	return put(1, id == 1 ? "session 1: PASS\n" : "session 2: PASS\n") != 0;
}
