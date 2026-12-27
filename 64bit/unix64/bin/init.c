/* Leader of a console window's session. It starts login, which becomes the
 * user's shell, and waits; a shell that a signal ends is started again through
 * login, one that exits ends the session. The kernel's PID 1 adopts orphans, so
 * this init has none to collect.
 */
#include "lib.h"

int main(int argc, char **argv, char **envp)
{
	static char *const login[] = {"login", NULL};
	static char *const environment[] = {NULL};
	int32_t status = 0;

	(void) argc; (void) argv; (void) envp;
	/* login shares this group until its shell has one, and undoes these. */
	handle(UNIX64_SIGTTOU, UNIX64_SIG_IGN);
	handle(UNIX64_SIGINT, UNIX64_SIG_IGN);
	handle(UNIX64_SIGQUIT, UNIX64_SIG_IGN);
	handle(UNIX64_SIGTSTP, UNIX64_SIG_IGN);
	/* One that cannot even start must not keep this busy for ever. */
	for (int attempt = 0; attempt < 5; attempt++) {
		int64_t pid, result;

		/* A shell that died may have left the terminal to another group. */
		(void) terminal(0, UNIX64_TTY_SETPGRP, (uint64_t) call(UNIX64_SYS_GETPGID, 0, 0, 0, 0));
		pid = call(UNIX64_SYS_FORK, 0, 0, 0, 0);
		if (pid == 0) {
			result = call(UNIX64_SYS_EXECVE, ADDRESS("/bin/login"), ADDRESS(login),
				ADDRESS(environment), 0);
			complain("init", "/bin/login", result);
			quit(127);
		}
		if (pid < 0) {
			complain("init", "fork", pid);
			return 1;
		}
		do {
			result = call(UNIX64_SYS_WAITPID, (uint64_t) pid, ADDRESS(&status), 0, 0);
		} while (result == -4);
		if ((status & 0x7f) == 0) { return status >> 8 & 0xff; }
		(void) put(2, "\ninit: 셸이 비정상 종료되어 다시 시작합니다.\n");
	}
	return 1;
}
