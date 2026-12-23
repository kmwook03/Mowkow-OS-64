/*
 * sh.c -- 콘솔에서 UNIX 셸로 들어가는 문
 *
 * 콘솔은 legacy 앱만 띄우므로, 이 앱이 ext2의 /bin/init으로 바뀐다. 그때
 * 창에 터미널이 생기고 init이 그 세션을 맡는다.
 */
#include <mowos.h>
#include <syscall.h>
#include "../../src64/include/uapi/unix64.h"

int main(int argc, char **argv)
{
	static const char message[] = "/bin/init을 실행할 수 없습니다.\n";
	char *const args[] = {"init", NULL};
	char *const environment[] = {NULL};

	(void) argc;
	(void) argv;
	(void) syscall3(UNIX64_SYS_EXECVE, (long) "/bin/init", (long) args, (long) environment);
	(void) write(1, message, sizeof(message) - 1);
	return 1;
}
