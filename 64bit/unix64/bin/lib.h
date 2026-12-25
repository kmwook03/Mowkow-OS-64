/* What the bundled UNIX programs share: raw system calls and a few helpers. */
#ifndef MOWKOW_UNIX_BIN_LIB_H
#define MOWKOW_UNIX_BIN_LIB_H

#include <mowkow/syscall64.h>
#include <stddef.h>
#include <stdint.h>

int main(int argc, char **argv, char **envp);
void quit(int status) __attribute__((noreturn));
int64_t call(uint64_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d);
#define ADDRESS(pointer) ((uint64_t) (uintptr_t) (pointer))

/* The compiler may call these for structures. */
void *memset(void *output, int value, size_t size);
void *memcpy(void *output, const void *input, size_t size);
size_t length(const char *text);
int equal(const char *a, const char *b);
static inline int named_as(const char *name, const char *english, const char *korean)
{
	return equal(name, english) || equal(name, korean);
}

/* All of it: 0 or the error. */
int64_t put_bytes(int fd, const void *bytes, size_t size);
int64_t put(int fd, const char *text);
/* Decimal digits of value, terminated; room for 21 bytes. Returns its length. */
size_t decimal(char *text, uint64_t value);
/* A whole decimal number up to 999999999, else -1. */
int64_t number(const char *text);
/* "who: what: <reason>" on standard error; error is a negative errno. */
void complain(const char *who, const char *what, int64_t error);

/* Terminal control and signals. */
int64_t terminal(int fd, unsigned int operation, uint64_t argument);
void handle(unsigned int signal, uintptr_t handler);

#endif
