/* The legacy console looks up programs and relative filenames on FAT.
 * Enter the same user VM as the UNIX shell via the execve bridge.
 */
#include <mowos.h>
#include <syscall.h>
#include "../../src64/include/uapi/unix64.h"

static long launch(int argc, char **argv, const char *program, const char *base)
{
	const char *args[] = {"python", NULL, NULL, NULL};
	const char *environment[] = {NULL};
	char path[512];
	size_t next = 1;

	if (strcmp(argv[0], "머꼬") == 0 || strcmp(argv[0], "머꼬.elf") == 0) {
		args[next++] = strcmp(base, "/") == 0 ? "/mowkow.py" : "/boot/mowkow.py";
	}
	if (argc == 2) {
		size_t prefix = argv[1][0] == '/' ? 0 : strlen(base);
		size_t size = strlen(argv[1]);

		if (prefix >= sizeof(path) || size >= sizeof(path) - prefix) { return -36; }
		memcpy(path, base, prefix);
		memcpy(path + prefix, argv[1], size + 1);
		args[next] = path;
	}
	return syscall3(UNIX64_SYS_EXECVE, (long) program, (long) args, (long) environment);
}

int main(int argc, char **argv)
{
	static const char usage[] = "사용법: 파이썬 [파일] 또는 머꼬 [파일]\n";
	static const char message[] = "파이썬을 실행할 수 없습니다.\n";

	if (argc < 1 || argc > 2) {
		(void) write(1, usage, sizeof(usage) - 1);
		return 2;
	}
#ifdef __aarch64__
	/* Pi boot media may be FAT-only or mounted under an ext2 root. */
	if (launch(argc, argv, "/boot/python.elf", "/boot/") == -2) {
		(void) launch(argc, argv, "/python.elf", "/");
	}
#else
	(void) launch(argc, argv, "/bin/python", "/boot/");
#endif
	(void) write(1, message, sizeof(message) - 1);
	return 1;
}
