#include <mowkow/syscall64.h>
#include <stdint.h>

void exec_probe_entry64(uintptr_t argc, char **argv);
void exec_probe_entry64(uintptr_t argc, char **argv)
{
	char *args[] = {"libcprobe", argc > 1 ? argv[1] : "1", "2", NULL};
	/* "threads" and "netPORT" are programs of their own. */
	const char *path = args[1][0] == 't' ? "/bin/pthreadprobe" :
		args[1][0] == 'n' ? "/bin/netprobe" : "/boot/libcprobe";
	char *env[] = {"MOWKOW_LIBC=static", NULL};
	static const char error[] = "libc: FAIL launcher\n";

	(void) unix64_syscall6(UNIX64_SYS_EXECVE, (uintptr_t) path,
		(uintptr_t) args, (uintptr_t) env, 0, 0, 0);
	(void) unix64_syscall6(2, 2, (uintptr_t) error, sizeof(error) - 1, 0, 0, 0);
	(void) unix64_syscall6(1, 1, 0, 0, 0, 0, 0);
	__builtin_trap();
}
