#define _GNU_SOURCE
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <vfs64.h>

#define CHECK64(condition) do { \
	if (!(condition)) { \
		fprintf(stderr, "VFS path check failed at line %d\n", __LINE__); \
		return 1; \
	} \
} while (0)

/* Expected components are joined with '|'; a final trailing-slash flag is
 * compared separately. Spelled out by hand, never derived from the parser.
 */
static int expect_path64(const char *text, int absolute, int directory,
	const char *expected)
{
	struct VFS_PATH64 path;
	char joined[512] = "";
	const char *name;
	size_t length, used = 0;
	int final = 0, finals = 0, count = 0;

	CHECK64(vfs_path_begin64(&path, text) == 0);
	CHECK64(path.absolute == absolute && path.directory == directory);
	while (vfs_path_next64(&path, &name, &length, &final) == 1) {
		CHECK64(length > 0 && length <= VFS_NAME_MAX64);
		CHECK64(memchr(name, '/', length) == NULL);
		CHECK64(used + length + 2 < sizeof(joined));
		if (count++ != 0) { joined[used++] = '|'; }
		memcpy(joined + used, name, length);
		used += length;
		joined[used] = '\0';
		finals += final;
	}
	CHECK64(strcmp(joined, expected) == 0);
	/* Exactly the last component is final; an exhausted cursor stays so. */
	CHECK64(finals == (count != 0) && final == (count != 0));
	CHECK64(vfs_path_next64(&path, &name, &length, &final) == 0);
	return 0;
}

static int expect_error64(const char *text, int error)
{
	struct VFS_PATH64 path = { (const char *) 0x1234, 7, 9 };

	CHECK64(vfs_path_begin64(&path, text) == error);
	CHECK64(path.cursor == (const char *) 0x1234 && path.absolute == 7 &&
		path.directory == 9);
	return 0;
}

static int test_components64(void)
{
	CHECK64(expect_path64("/", 1, 1, "") == 0);
	CHECK64(expect_path64("///", 1, 1, "") == 0);
	CHECK64(expect_path64("a", 0, 0, "a") == 0);
	CHECK64(expect_path64("/a/b", 1, 0, "a|b") == 0);
	CHECK64(expect_path64("//a///b//", 1, 1, "a|b") == 0);
	CHECK64(expect_path64("a/./../b", 0, 0, "a|.|..|b") == 0);
	CHECK64(expect_path64(".", 0, 0, ".") == 0);
	CHECK64(expect_path64("..", 0, 0, "..") == 0);
	CHECK64(expect_path64("file/.", 0, 0, "file|.") == 0);
	CHECK64(expect_path64("dir/", 0, 1, "dir") == 0);
	CHECK64(expect_path64("...", 0, 0, "...") == 0);
	CHECK64(expect_path64("/한글/파일.txt", 1, 0, "한글|파일.txt") == 0);
	CHECK64(expect_path64("/\xf0\x9f\x98\x80", 1, 0, "\xf0\x9f\x98\x80") == 0);
	CHECK64(expect_path64("a b/ c", 0, 0, "a b| c") == 0);
	return 0;
}

static int test_errors64(void)
{
	CHECK64(expect_error64(NULL, -22) == 0);
	CHECK64(vfs_path_begin64(NULL, "/") == -22);
	CHECK64(expect_error64("", -2) == 0);
	/* Malformed UTF-8: stray continuation, invalid lead, truncated sequence,
	 * overlong '/', UTF-16 surrogate and a scalar past U+10FFFF.
	 */
	CHECK64(expect_error64("/a/\x80", -84) == 0);
	CHECK64(expect_error64("\xff", -84) == 0);
	CHECK64(expect_error64("a\xe3\x81", -84) == 0);
	CHECK64(expect_error64("\xe3\x81/b", -84) == 0);
	CHECK64(expect_error64("a\xc0\xaf" "b", -84) == 0);
	CHECK64(expect_error64("\xed\xa0\x80", -84) == 0);
	CHECK64(expect_error64("\xf4\x90\x80\x80", -84) == 0);
	return 0;
}

static int begins64(const char *text)
{
	struct VFS_PATH64 path;

	return vfs_path_begin64(&path, text);
}

static int test_limits64(void)
{
	static char text[VFS_PATH_MAX64 + 2];
	long page = sysconf(_SC_PAGESIZE);
	char *region;
	char *path;

	/* NAME_MAX is per component, in bytes; a slash resets the count. */
	memset(text, 'n', VFS_NAME_MAX64);
	text[VFS_NAME_MAX64] = '\0';
	CHECK64(expect_path64(text, 0, 0, text) == 0);
	text[VFS_NAME_MAX64] = 'n';
	text[VFS_NAME_MAX64 + 1] = '\0';
	CHECK64(expect_error64(text, -36) == 0);
	text[VFS_NAME_MAX64 - 1] = '/';
	CHECK64(begins64(text) == 0);
	/* 85 Hangul syllables are 255 bytes; one more byte is too long. */
	memset(text, 0, sizeof(text));
	for (size_t i = 0; i < 85; i++) { memcpy(text + i * 3, "가", 3); }
	CHECK64(strlen(text) == 255 && begins64(text) == 0);
	text[255] = 'x';
	CHECK64(expect_error64(text, -36) == 0);
	/* PATH_MAX counts the NUL: 4095 bytes fit, 4096 without NUL do not. */
	for (size_t i = 0; i < VFS_PATH_MAX64; i++) { text[i] = i % 64 == 0 ? '/' : 'p'; }
	text[VFS_PATH_MAX64 - 1] = '\0';
	CHECK64(begins64(text) == 0);
	text[VFS_PATH_MAX64 - 1] = 'p';
	text[VFS_PATH_MAX64] = '\0';
	CHECK64(expect_error64(text, -36) == 0);
	/* The scan never reads past VFS_PATH_MAX64 bytes: end at a guard page. */
	CHECK64(page > 0 && VFS_PATH_MAX64 <= page);
	region = mmap(NULL, (size_t) page * 2, PROT_READ | PROT_WRITE,
		MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	CHECK64(region != MAP_FAILED);
	CHECK64(mprotect(region + page, (size_t) page, PROT_NONE) == 0);
	path = region + page - VFS_PATH_MAX64;
	memcpy(path, text, VFS_PATH_MAX64);
	CHECK64(expect_error64(path, -36) == 0);
	CHECK64(munmap(region, (size_t) page * 2) == 0);
	return 0;
}

static int join_is64(const char *base, const char *text, const char *expected)
{
	static char out[VFS_PATH_MAX64];

	CHECK64(vfs_path_join64(out, base, text) == 0 && strcmp(out, expected) == 0);
	return 0;
}

/* Canonical text: "" is "/", no ".", "..", empty or trailing components. */
static int test_join64(void)
{
	static char base[VFS_PATH_MAX64], out[VFS_PATH_MAX64];

	CHECK64(join_is64("", "/", "") == 0);
	CHECK64(join_is64("", ".", "") == 0);
	CHECK64(join_is64("", "a/b", "/a/b") == 0);
	CHECK64(join_is64("/a/b", "..", "/a") == 0);
	CHECK64(join_is64("/a", "../..", "") == 0);
	CHECK64(join_is64("/a", "./b//c/", "/a/b/c") == 0);
	CHECK64(join_is64("/a/b", "/x/../y", "/y") == 0);
	CHECK64(join_is64("/a", "b/../../../c", "/c") == 0);
	CHECK64(join_is64("/한글", "../파일/", "/파일") == 0);
	CHECK64(join_is64("/a", "...", "/a/...") == 0);
	CHECK64(vfs_path_join64(out, "/a", "") == -2);
	CHECK64(vfs_path_join64(out, "/a", "\xff") == -84);
	/* The result, with its NUL, must fit VFS_PATH_MAX64. */
	base[0] = '/';
	memset(base + 1, 'b', VFS_PATH_MAX64 - 7);
	base[VFS_PATH_MAX64 - 6] = '\0';
	CHECK64(vfs_path_join64(out, base, "abcd") == 0 && strlen(out) == VFS_PATH_MAX64 - 1);
	CHECK64(vfs_path_join64(out, base, "abcde") == -36);
	CHECK64(vfs_path_join64(out, base, "abcde/..") == -36);
	CHECK64(vfs_path_join64(out, base, "../abcde") == 0 && strcmp(out, "/abcde") == 0);
	return 0;
}

int main(void)
{
	CHECK64(test_components64() == 0);
	CHECK64(test_errors64() == 0);
	CHECK64(test_limits64() == 0);
	CHECK64(test_join64() == 0);
	puts("VFS path: components, UTF-8, NAME_MAX, PATH_MAX, guard page and join: PASS");
	return 0;
}
