#ifndef MOWKOW64_FD64_H
#define MOWKOW64_FD64_H

#include <stddef.h>
#include <stdint.h>
#include <file_api64.h>

#define FD64_NAME_LEN 11
/* VFAT은 UTF-16 255단위까지 허용하지만, 이 커널은 이름을 실어 나르는
   버퍼를 스택에 두려고 더 짧게 자른다. 이름을 받는 모든 경로가 두 한계를
   함께 지킨다. */
/* Valid UTF-8 names round-trip as UTF-16; a surrogate pair counts as two units.
 * Malformed UTF and names exceeding either limit are rejected before lookup.
 */
#define FD64_LFN_MAX_UNITS 52
#define FD64_NAME_MAX FILE_NAME_CAPACITY64

struct FDINFO64 {
	uint8_t name[8];
	uint8_t ext[3];
	uint8_t type;
	uint8_t reserved[8];
	uint16_t clustno_hi;
	uint16_t time;
	uint16_t date;
	uint16_t clustno;
	uint32_t size;
} __attribute__((packed));

_Static_assert(offsetof(struct FDINFO64, type) == 11,
	"FAT directory attribute offset mismatch");
_Static_assert(offsetof(struct FDINFO64, clustno_hi) == 20,
	"FAT32 high cluster offset mismatch");
_Static_assert(offsetof(struct FDINFO64, clustno) == 26,
	"FAT32 low cluster offset mismatch");
_Static_assert(offsetof(struct FDINFO64, size) == 28,
	"FAT directory size offset mismatch");
_Static_assert(sizeof(struct FDINFO64) == 32,
	"FAT directory entry must be 32 bytes");

/* 디렉터리 항목이 어디 있는지. FAT32의 루트는 클러스터 체인이라 고정 배열
   번호로는 자리를 짚을 수 없다. cluster == 0은 "항목 없음", 즉 닫힌
   핸들이라는 뜻이다. */
struct FDPOS64 {
	uint32_t cluster;
	uint32_t offset;
};

/* 캐시된 블록은 밀려날 수 있으므로 핸들이 그 안을 가리켜서는 안 된다.
   대신 디렉터리 항목의 사본과 그 항목이 디스크에서 있던 자리를 들고 있다. */
/* The cached directory entry is the metadata shared by every handle naming a
 * file: each mutation writes it back under the filesystem mutex, and every
 * read/write/seek/truncate reloads `info` from it first. A stale copy could
 * otherwise follow clusters another handle freed and a new file now owns.
 * `cluster` caches the cursor's cluster; `epoch` records the chain-free epoch
 * it was computed in, so a reload recomputes it after any cluster was freed.
 */
struct FDHANDLE64 {
	struct FDINFO64 info;
	struct FDPOS64 dir;
	uint32_t pos;
	uint32_t cluster;
	uint32_t epoch;
};

/* All public operations are task-context only and may sleep on the filesystem
   mutex. They must not be called from IRQ handlers. */
/* Checked APIs leave output metadata/handles unchanged on failure. OPEN
 * validates absence before creation; lookup I/O errors never mean ENOENT.
 * READ may advance/copy a prefix on EIO; discard it. Legacy APIs stay intact.
 */
int fd64_stat_checked(struct FDHANDLE64 *fh, const char *name,
	struct FILE_INFO64 *info);
/* Kernel-only OPEN flag, never on the SYS_FILE wire. Requires FILE_CREATE64;
 * an existing name (directory or root included) is EEXIST. Lookup and create
 * share one filesystem-mutex hold, so concurrent EXCL opens cannot both create.
 */
#define FD64_OPEN_EXCL 8U
/* VFS only: opens to run, so execute permission replaces reading. */
#define FD64_OPEN_EXEC64 16U
/* VFS only, tmpfs alone: with CREATE and EXCL makes a socket file, else lets one
 * be opened, which is otherwise ENXIO.
 */
#define FD64_OPEN_SOCKET64 32U
/* VFS only: follow the final mount and open a directory for reading. */
#define FD64_OPEN_DIRECTORY64 64U
/* VFS only: permission bits of a file CREATE makes, umask applied. */
#define FD64_OPEN_MODE64(mode) ((unsigned int) (mode) << 16)
int fd64_open_checked(struct FDHANDLE64 *fh, const char *name, unsigned int flags);
/* Task context. Find a root entry, file or directory, without opening or
 * mutating it. Returns 0, -EINVAL (NULL or invalid FAT name), -ENOENT or -EIO;
 * *fh is written only on success.
 */
int fd64_lookup_entry_checked(struct FDHANDLE64 *fh, const char *name);
/* One root entry at or after slot start, with its next slot. name must have
 * FD64_NAME_MAX bytes. Returns 1, 0 at end, or negative errno.
 */
int fd64_readdir_checked(uint32_t start, struct FDINFO64 *info, struct FDPOS64 *at,
	char *name, uint32_t *next);
int64_t fd64_read_checked(struct FDHANDLE64 *fh, void *dst, size_t size);
/* Reload, then seek a copy and commit it only on success. Returns the offset,
 * -EINVAL for a negative position or bad whence, -ENOTSUP beyond EOF, or -EIO.
 */
int64_t fd64_seek_checked(struct FDHANDLE64 *fh, int64_t offset, int whence);
int fd64_init(void);
uint32_t fd64_file_count(void);
/* `index`번째 항목을 *out에, 그 이름을 `name`에 복사한다. 이름은 긴 이름이
   있으면 긴 이름, 없으면 8.3 이름이다. 둘 다 NULL이어도 된다. 항목이 있으면
   1, 없으면 0을 돌려준다. */
int fd64_file_at(uint32_t index, struct FDINFO64 *out, char *name, size_t name_size);
int fd64_open(struct FDHANDLE64 *fh, const char *name);
size_t fd64_read(struct FDHANDLE64 *fh, void *dst, size_t request_size);
uint32_t fd64_next_cluster(uint32_t cluster);
int fd64_create(struct FDHANDLE64 *fh, const char *name);
size_t fd64_write(struct FDHANDLE64 *fh, const void *src, size_t size);
/* Task context. Returns a signed count or -EINVAL/-EIO/-EROFS/-EFBIG/-ENOSPC;
 * fd64_write maps every failure to 0 for legacy callers.
 */
int64_t fd64_write_checked(struct FDHANDLE64 *fh, const void *src, size_t size);
int fd64_truncate(struct FDHANDLE64 *fh, uint32_t size);
/* Task context. Reload, then resize to `size`, keeping the cursor (clamped to
 * a shrunken EOF). Growth writes zeros; a failed growth shrinks back first.
 * Returns 0, -EINVAL (negative size or closed handle), -EFBIG (beyond the
 * 32-bit FAT size), -EROFS, -ENOSPC or -EIO.
 */
int fd64_truncate_checked(struct FDHANDLE64 *fh, int64_t size);
/* Task context. Write back every dirty sector in data/FAT/directory order and
 * flush the device. The volume shares one cache, so this covers every file.
 * A non-NULL handle is reloaded first; a vanished entry is EIO. Returns 0,
 * -EINVAL for a closed handle, -EIO, or the device flush errno. Failure keeps
 * dirty data. Unlike fd64_shutdown() it never seals the volume.
 */
int fd64_fsync_checked(struct FDHANDLE64 *fh);
/* dirty 섹터만 내보낸다. 내보낸 섹터 수를 돌려주고, 입출력 오류면 -1. */
int fd64_sync(void);
/* Task context: drain writers under the filesystem mutex, write back in
 * data/FAT/directory order, flush the device, then seal the volume read-only.
 * Returns 0 or negative errno. Failure never authorizes power removal; retry
 * remains possible, preserving any read-only state set by writeback recovery.
 */
int fd64_shutdown(void);

#endif
