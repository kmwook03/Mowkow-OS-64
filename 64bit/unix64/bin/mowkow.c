/* Keep the module search path independent of the caller's working directory. */
#include "lib.h"

int main(int argc, char **argv, char **envp)
{
	const char *args[] = {"python", "/lib/mowkow/mowkow.py", NULL, NULL};
	int64_t error;

	if (argc > 2) {
		(void) put(2, "사용법: 머꼬 [파일]\n");
		return 2;
	}
	if (argc == 2) { args[2] = argv[1]; }
	error = call(UNIX64_SYS_EXECVE, ADDRESS("/bin/python"), ADDRESS(args), ADDRESS(envp), 0);
	complain("머꼬", "/bin/python", error);
	return 126;
}
