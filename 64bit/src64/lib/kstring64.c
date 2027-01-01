/*
 * kstring64.c -- 커널이 쓰는 최소 문자열/메모리 함수
 *
 * 자유 실행(freestanding) 빌드라 libc가 없다. 컴파일러가 memcpy/memset을
 * 알아서 불러 쓰기도 하므로 이름과 반환값은 표준 그대로 맞춘다.
 */
#include <kstring64.h>
#include <stdint.h>

/* fork copies and exec clears megabytes; a byte at a time that takes most of a
 * second under emulation. Unaligned access is not an option on AArch64.
 */
typedef uint64_t __attribute__((may_alias)) word_t64;

void *memcpy(void *dst, const void *src, size_t n)
{
	uint8_t *d = (uint8_t *) dst;
	const uint8_t *s = (const uint8_t *) src;

	/* Rows a glyph height apart have the same alignment even with
	 * an odd surface stride. Peel the prefix before using word loads.
	 */
	if (n >= 8 && (((uintptr_t) d ^ (uintptr_t) s) & 7) == 0) {
		while ((uintptr_t) d & 7) {
			*d++ = *s++;
			n--;
		}
		for (; n >= 32; n -= 32, d += 32, s += 32) {
			word_t64 *out = (void *) d;
			const word_t64 *in = (const void *) s;
			word_t64 w0 = in[0], w1 = in[1], w2 = in[2], w3 = in[3];

			out[0] = w0;
			out[1] = w1;
			out[2] = w2;
			out[3] = w3;
		}
		for (; n >= 8; n -= 8, d += 8, s += 8) {
			*(word_t64 *) (void *) d = *(const word_t64 *) (const void *) s;
		}
	}
	while (n-- > 0) {
		*d++ = *s++;
	}
	return dst;
}

void *memset(void *dst, int c, size_t n)
{
	uint8_t *d = (uint8_t *) dst;

	if (n >= 8) {
		word_t64 fill = (uint8_t) c * 0x0101010101010101ULL;

		while ((uintptr_t) d & 7) {
			*d++ = (uint8_t) c;
			n--;
		}
		for (; n >= 32; n -= 32, d += 32) {
			word_t64 *out = (void *) d;

			out[0] = out[1] = out[2] = out[3] = fill;
		}
		for (; n >= 8; n -= 8, d += 8) {
			*(word_t64 *) (void *) d = fill;
		}
	}
	while (n-- > 0) {
		*d++ = (uint8_t) c;
	}
	return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
	uint8_t *d = (uint8_t *) dst;
	const uint8_t *s = (const uint8_t *) src;

	if (d == s || n == 0) {
		return dst;
	}
	if (d < s) {
		while (n-- > 0) {
			*d++ = *s++;
		}
	} else {
		d += n;
		s += n;
		while (n-- > 0) {
			*--d = *--s;
		}
	}
	return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
	const uint8_t *pa = (const uint8_t *) a;
	const uint8_t *pb = (const uint8_t *) b;

	while (n-- > 0) {
		if (*pa != *pb) {
			return (int) *pa - (int) *pb;
		}
		pa++;
		pb++;
	}
	return 0;
}

size_t strlen(const char *s)
{
	size_t n = 0;

	while (s[n] != '\0') {
		n++;
	}
	return n;
}

int strcmp(const char *a, const char *b)
{
	while (*a != '\0' && *a == *b) {
		a++;
		b++;
	}
	return (int) (unsigned char) *a - (int) (unsigned char) *b;
}

int strncmp(const char *a, const char *b, size_t n)
{
	while (n > 0 && *a != '\0' && *a == *b) {
		a++;
		b++;
		n--;
	}
	if (n == 0) {
		return 0;
	}
	return (int) (unsigned char) *a - (int) (unsigned char) *b;
}

char *strchr(const char *s, int c)
{
	while (*s != '\0') {
		if (*s == (char) c) {
			return (char *) s;
		}
		s++;
	}
	if ((char) c == '\0') {
		return (char *) s;
	}
	return NULL;
}

char *strcpy(char *dst, const char *src)
{
	char *d = dst;

	while ((*d++ = *src++) != '\0') {
	}
	return dst;
}

char *strncpy(char *dst, const char *src, size_t n)
{
	size_t i;

	for (i = 0; i < n && src[i] != '\0'; i++) {
		dst[i] = src[i];
	}
	for (; i < n; i++) {
		dst[i] = '\0';
	}
	return dst;
}
