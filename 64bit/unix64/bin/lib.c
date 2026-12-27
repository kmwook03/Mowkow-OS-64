#include "lib.h"

void signal_restorer(void);
__asm__ (".text\nsignal_restorer:\n"
#ifdef __aarch64__
	"mov x8, #0x114\nsvc #0\nbrk #0\n");
#else
	"mov $0x114, %eax\nint $0x80\nud2\n");
#endif
_Static_assert(UNIX64_SYS_SIGNAL_RETURN == 0x114, "signal restorer");

/* crt1.S calls this with the initial stack: argc, argv, NULL, envp. */
void __mlibc_entry(uintptr_t *stack, int (*start)(int, char **, char **));
void __mlibc_entry(uintptr_t *stack, int (*start)(int, char **, char **))
{
	char **argv = (char **) (stack + 1);

	quit(start((int) stack[0], argv, argv + stack[0] + 1));
}

#ifndef UNIX64_KSTRING
void *memset(void *output, int value, size_t size)
{
	for (size_t i = 0; i < size; i++) { ((char *) output)[i] = (char) value; }
	return output;
}

void *memcpy(void *output, const void *input, size_t size)
{
	for (size_t i = 0; i < size; i++) { ((char *) output)[i] = ((const char *) input)[i]; }
	return output;
}

#endif

int64_t call(uint64_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
	return unix64_syscall6(number, a, b, c, d, 0, 0);
}

void quit(int status)
{
	(void) call(UNIX64_SYS_EXIT, (uint64_t) status, 0, 0, 0);
	__builtin_trap();
}

size_t length(const char *text)
{
	size_t size = 0;

	while (text[size] != '\0') { size++; }
	return size;
}

int equal(const char *a, const char *b)
{
	while (*a != '\0' && *a == *b) { a++; b++; }
	return *a == *b;
}

int64_t put_bytes(int fd, const void *bytes, size_t size)
{
	size_t done = 0;

	while (done < size) {
		int64_t count = call(UNIX64_SYS_WRITE, (uint64_t) fd,
			ADDRESS((const char *) bytes + done), size - done, 0);

		if (count == -4) { continue; }
		if (count < 0) { return count; }
		done += (size_t) count;
	}
	return 0;
}

int64_t put(int fd, const char *text) { return put_bytes(fd, text, length(text)); }

size_t decimal(char *text, uint64_t value)
{
	char digits[20];
	size_t count = 0, size = 0;

	do { digits[count++] = (char) ('0' + value % 10); value /= 10; } while (value != 0);
	while (count > 0) { text[size++] = digits[--count]; }
	text[size] = '\0';
	return size;
}

int64_t number(const char *text)
{
	int64_t value = 0;

	if (*text == '\0') { return -1; }
	for (; *text != '\0'; text++) {
		if (*text < '0' || *text > '9' || value > 99999999) { return -1; }
		value = value * 10 + *text - '0';
	}
	return value;
}

void complain(const char *who, const char *what, int64_t error)
{
	static const struct { int error; const char *text; } reasons[] = {
		{1, "허용되지 않습니다"}, {2, "그런 파일이나 디렉터리가 없습니다"},
		{5, "입출력 오류입니다"}, {7, "인자가 너무 깁니다"}, {8, "실행 파일이 아닙니다"},
		{9, "열리지 않은 파일입니다"}, {11, "자원이 부족합니다"}, {12, "메모리가 부족합니다"},
		{13, "권한이 없습니다"}, {17, "이미 있습니다"}, {20, "디렉터리가 아닙니다"},
		{21, "디렉터리입니다"}, {23, "열린 파일이 너무 많습니다"},
		{24, "열린 파일이 너무 많습니다"}, {28, "공간이 부족합니다"},
		{30, "읽기 전용입니다"}, {36, "경로가 너무 깁니다"},
		{39, "디렉터리가 비어 있지 않습니다"},
	};
	const char *text = NULL;
	char digits[21];

	for (size_t i = 0; i < sizeof(reasons) / sizeof(reasons[0]); i++) {
		if (reasons[i].error == -error) { text = reasons[i].text; }
	}
	(void) put(2, who);
	(void) put(2, ": ");
	(void) put(2, what);
	(void) put(2, text != NULL ? ": " : ": 오류 ");
	if (text == NULL) { (void) decimal(digits, (uint64_t) -error); }
	(void) put(2, text != NULL ? text : digits);
	(void) put(2, "\n");
}

int64_t terminal(int fd, unsigned int operation, uint64_t argument)
{
	return call(UNIX64_SYS_TTY_CONTROL, (uint64_t) fd, operation, argument, 1);
}

void handle(unsigned int signal, uintptr_t handler)
{
	struct UNIX_SIGACTION64 action = {handler, (uintptr_t) signal_restorer, 0, 0};

	(void) call(UNIX64_SYS_SIGACTION, signal, ADDRESS(&action), 0, 0);
}
