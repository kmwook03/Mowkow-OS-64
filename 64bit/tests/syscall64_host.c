#include <arch/arch64.h>
#include <assert.h>
#include <console64.h>
#include <fd64.h>
#include <interrupt64.h>
#include <arch/platform64.h>
#include <memory64.h>
#include <mtask64.h>
#include <pipe64.h>
#include <net64.h>
#include <process64.h>
#include <process_file64.h>
#include <stdio.h>
#include <string.h>
#include <syscall64.h>
#include <timer64.h>
#include <uapi/unix64.h>
#include <unix_wait64.h>

#define ERROR64 ((uint64_t) -1)
#define CHECK64(condition) do { \
	if (!(condition)) { \
		fprintf(stderr, "syscall check failed at line %d\n", __LINE__); \
		return 1; \
	} \
} while (0)

struct TIMERCTL64 timerctl64;
static struct PROCESS64 process;
static struct PROCESS64 *current;
static int console_token;
_Alignas(16) static uint8_t user_buffer[512];
static uint64_t last_action;
static int abi_error;
static int open_result;
static int create_result;
static int truncate_result;
static int seek_result;
static int seek_mutate64;
static uint32_t open_calls;
static uint32_t create_calls;
static uint32_t truncate_calls;
static uint32_t write_calls;
static uint32_t seek_calls;
static int64_t last_offset;
static int last_whence;
static int64_t io_result;
static int64_t console_read_result;
static uint32_t console_reads;
static uint32_t console_writes;
static int raw_mode;
static uint32_t mode_calls;
static uint64_t screen_size;
static uint64_t key_event;
static uint32_t move_calls;
static uint32_t clear_calls;
static uint32_t attr_calls;
static uint32_t flush_calls;
static uint32_t last_row;
static uint32_t last_col;
static uint32_t last_rows;
static uint32_t last_cols;
static uint8_t last_fg;
static uint8_t last_bg;
static size_t user_limit;
static int readonly64, io_failure64;
static unsigned char snapshot64[512];
static int mutate_user_name;
static int name_error;
static char opened_name[FD64_NAME_MAX];
static char created_name[FD64_NAME_MAX];
static uintptr_t opened_name_pointer;
static uintptr_t created_name_pointer;
static unsigned char space_token64;
static unsigned int pins64;
static int pin_failure64;
static struct TASK64 wait_task64;
static int irq_off64, wait_mode64, close_wait64, wake_calls64, wake_error64;
static uint64_t wait_start64;
static struct PROCESS64 *opening_process64;
static int opening_fd64;

uint64_t platform_irq_save64(void)
{
	uint64_t old = irq_off64;

	irq_off64 = 1;
	return old;
}
void platform_irq_restore64(uint64_t old) { irq_off64 = (int) old; }
struct TASK64 *task_now64(void) { return &wait_task64; }
int console64_close_requested(const struct CONSOLE64 *console)
{
	(void) console;
	return close_wait64;
}
int task_run64(struct TASK64 *task, int level, int priority)
{
	assert(irq_off64 && task == &wait_task64 && level == -1 && priority == 0);
	wake_calls64++;
	return wake_error64;
}
int task_sleep_prepare64(struct TASK64 *task)
{
	assert(irq_off64 && task == &wait_task64 && pins64 == 1);
	if (wait_mode64 == 3) { return -12; }
	if (wait_mode64 == 1) { assert(unix_futex_wake64((uintptr_t) user_buffer) == 1); }
	return 0;
}
int task_sleep_commit64(struct TASK64 *task)
{
	assert(!irq_off64 && task == &wait_task64 && pins64 == 1);
	if (wait_mode64 == 1) { assert(wake_calls64 == 1); return 0; }
	if (wait_mode64 == 2) {
		unix_wait_tick64(wait_start64 + 1);
		assert(wake_calls64 == 0);
		unix_wait_tick64(wait_start64 + 2);
		assert(wake_calls64 == 1);
		return 0;
	}
	if (wait_mode64 == 4) { close_wait64 = 1; unix_wait_tick64(wait_start64 + 1); return 0; }
	if (wait_mode64 == 5) { return -22; }
	if (wait_mode64 == 6) {
		wake_error64 = -12;
		assert(unix_futex_wake64((uintptr_t) user_buffer) == 1);
		assert(wake_calls64 == 1);
		wake_error64 = 0;
		unix_wait_tick64(wait_start64 + 1);
		assert(wake_calls64 == 2);
		return 0;
	}
	assert(!"unexpected futex sleep");
	return -22;
}

int process64_execve_user64(const char *path, const void *argv, const void *envp)
{
	(void) path; (void) argv; (void) envp;
	return -38;
}
static struct MUTEX64 *held_mutex64;
static int mutex_error64;
int mutex64_lock(struct MUTEX64 *mutex)
{
	assert(held_mutex64 == NULL);
	if (mutex_error64) { return mutex_error64; }
	held_mutex64 = mutex;
	return 0;
}
int mutex64_unlock(struct MUTEX64 *mutex)
{
	assert(held_mutex64 == mutex);
	held_mutex64 = NULL;
	return 0;
}
int64_t process64_fork_user64(const void *frame, const void *fp)
{
	(void) frame; (void) fp; return -38;
}
int64_t process64_wait_user64(int64_t pid, void *status, uint64_t options)
{
	(void) pid; (void) status; (void) options; return -38;
}
void process64_wake_tick64(void) { }
void net64_tick(void) { }
void net64_settle(void) { }
/* INET needs lwIP: tools/socket_regression64.py tests it in QEMU. */
int inet64_create(struct SOCKET64 *socket) { (void) socket; return -105; }
int inet64_bind(struct SOCKET64 *socket, const struct UNIX_ADDRESS64 *address)
{
	(void) socket; (void) address;
	return -22;
}
int inet64_listen(struct SOCKET64 *socket) { (void) socket; return -22; }
void inet64_accepted(struct SOCKET64 *socket) { (void) socket; }
int inet64_connect(struct UNIX_FILE64 *file, const struct UNIX_ADDRESS64 *address)
{
	(void) file; (void) address;
	return -22;
}
void inet64_shutdown(struct SOCKET64 *socket, uint64_t how) { (void) socket; (void) how; }
int64_t inet64_send(struct UNIX_FILE64 *file, const void *buffer, size_t size,
	unsigned int flags, const struct UNIX_ADDRESS64 *address)
{
	(void) file; (void) buffer; (void) size; (void) flags; (void) address;
	return -22;
}
int64_t inet64_receive(struct UNIX_FILE64 *file, void *buffer, size_t size,
	unsigned int flags, struct UNIX_ADDRESS64 *address, uint32_t *result_flags)
{
	(void) file; (void) buffer; (void) size; (void) flags; (void) address; (void) result_flags;
	return -22;
}
int inet64_option(struct SOCKET64 *socket, uint64_t option, int64_t *value, int writing)
{
	(void) socket; (void) option; (void) value; (void) writing;
	return -92;
}
int inet64_poll(const struct SOCKET64 *socket) { (void) socket; return 0; }
void inet64_free(struct SOCKET64 *socket) { (void) socket; }
struct MEMMAN64 memman64;
struct TASKCTL64 taskctl64;
static int shutdown_calls64;

size_t memman64_total(const struct MEMMAN64 *man)
{
	assert(man == &memman64);
	return 2049;
}

struct CONSOLE64 *console64_create(void) { return NULL; }
void shutdown64(struct CONSOLE64 *con)
{
	assert(con != NULL && con == process.console);
	shutdown_calls64++;
}
static int pipe_alloc_fail64;
uintptr_t memman64_alloc_4k(struct MEMMAN64 *man, size_t size)
{
	static uint8_t buffers[PIPE64_MAX][PIPE64_CAPACITY];
	static unsigned int used;

	assert(man == &memman64 && size == PIPE64_CAPACITY && irq_off64);
	if (pipe_alloc_fail64) { return 0; }
	/* One buffer per pipe slot, kept for good. */
	assert(used < PIPE64_MAX);
	return (uintptr_t) buffers[used++];
}
/* pipe_peer64 is the other process, run while this one sleeps. */
static int (*pipe_peer64)(void);
static const void *slept_on64, *woken_on64;
int process64_wait_time64(const void *channel, uint64_t ticks)
{
	assert(ticks == 0);
	return process64_wait_on64(channel);
}

/* Time passes, or the peer runs, and the poller looks again. */
static uint64_t poll_ticks64;
static int polls64;
int process64_wait_any64(uint64_t ticks)
{
	int status = 0;

	assert(irq_off64);
	polls64++;
	irq_off64 = 0;
	if (pipe_peer64 != NULL) { status = pipe_peer64(); }
	else { assert(ticks > 0); poll_ticks64 += ticks - (ticks > 1); }
	unix_wait_tick64(poll_ticks64);
	irq_off64 = 1;
	return status;
}

int process64_wait_on64(const void *channel)
{
	int status;

	assert(irq_off64 && channel != NULL && pipe_peer64 != NULL);
	slept_on64 = channel;
	irq_off64 = 0;
	status = pipe_peer64();
	irq_off64 = 1;
	/* A sleeper whose condition changed without a wake would hang. */
	assert(status != 0 || woken_on64 == channel);
	return status;
}
void process64_wake_on64(const void *channel) { assert(irq_off64); woken_on64 = channel; }
int process64_interrupted64(const struct PROCESS_THREAD64 *thread)
{
	return console64_close_requested(thread->process->console);
}
struct PROCESS_THREAD64 *process64_current_thread(void) { return &current->thread; }
int process64_signal_send64(int64_t pid) { (void) pid; return -38; }
int process64_signal_set64(uintptr_t handler, uintptr_t restorer)
{
	(void) handler; (void) restorer; return -38;
}
#include "tty_console_stub64.h"

/* signal64.c has its own fixture; these record what reaches it. */
static uint64_t signal_args64[3], interrupted64[2];
static int sent64;
static int64_t signal_call64(uint64_t a, uint64_t b, uint64_t c)
{
	signal_args64[0] = a; signal_args64[1] = b; signal_args64[2] = c;
	return 5;
}
int64_t signal64_action(uint64_t number, const void *action, void *old)
{
	return signal_call64(number, (uintptr_t) action, (uintptr_t) old);
}
static uint64_t mask_begun64;
static int mask_active64;
void signal64_mask_begin64(uint64_t mask) { mask_begun64 = mask; mask_active64 = 1; }
void signal64_mask_end64(void) { mask_active64 = 0; }
int64_t signal64_mask(uint64_t how, uint64_t mask) { return signal_call64(how, mask, 1); }
int64_t signal64_suspend(uint64_t mask) { (void) signal_call64(mask, 0, 2); return -4; }
int64_t signal64_kill(int64_t pid, uint64_t number)
{
	return signal_call64((uint64_t) pid, number, 3);
}
int64_t signal64_kill_thread(int64_t tid, uint64_t number)
{
	return signal_call64((uint64_t) tid, number, 8);
}
int64_t signal64_pending(void) { return signal_call64(0, 0, 9); }
int64_t signal64_itimer(const void *input, void *output)
{
	return signal_call64((uintptr_t) input, (uintptr_t) output, 14);
}
int64_t process64_thread_user64(const void *frame, const void *fp, uintptr_t entry,
	uintptr_t stack, uintptr_t tls, uintptr_t argument)
{
	assert(frame != NULL && fp == NULL && tls == 33 && argument == 44);
	return signal_call64(entry, stack, 10);
}
int64_t unix_mmap64(struct PROCESS64 *owner, uint64_t address, uint64_t size,
	uint64_t protection, uint64_t flags, uint64_t fd, uint64_t offset)
{
	assert(owner == &process && protection == 33 && flags == 44 && fd == 55 && offset == 0x12345678);
	return signal_call64(address, size, 11);
}
int unix_munmap64(struct PROCESS64 *owner, uint64_t address, uint64_t size)
{
	assert(owner == &process);
	return (int) signal_call64(address, size, 12);
}
int unix_mprotect64(struct PROCESS64 *owner, uint64_t address, uint64_t size,
	uint64_t protection)
{
	assert(owner == &process && protection == 33);
	return (int) signal_call64(address, size, 13);
}
int unix_msync64(struct PROCESS64 *owner, uint64_t address, uint64_t size, uint64_t flags)
{
	assert(owner == &process && flags == 33);
	return (int) signal_call64(address, size, 15);
}
/* No file is mapped here. */
struct FILE_MAP64;
int file_map_regular64(const struct UNIX_FILE64 *file) { (void) file; return 0; }
int file_map_lock64(void) { return 0; }
void file_map_unlock64(void) { }
int file_map_find64(const struct UNIX_FILE64 *file, struct FILE_MAP64 **map)
{
	(void) file; *map = NULL; return 0;
}
void file_map_read64(const struct FILE_MAP64 *map, void *buffer, size_t size, uint64_t offset)
{
	(void) map; (void) buffer; (void) size; (void) offset;
}
void file_map_write64(struct FILE_MAP64 *map, const void *buffer, size_t size, uint64_t offset)
{
	(void) map; (void) buffer; (void) size; (void) offset;
}
void file_map_resize64(struct FILE_MAP64 *map, uint64_t size) { (void) map; (void) size; }
int file_map_sync64(struct FILE_MAP64 *map) { (void) map; return 0; }
static unsigned int credentials_begun64;
const struct UNIX_CREDENTIALS64 *credentials64_current(void) { return &process.credentials; }
void credentials64_begin(void) { credentials_begun64++; }
int64_t credentials64_get(void *output) { return signal_call64((uintptr_t) output, 0, 16); }
int64_t credentials64_set_ids(uint64_t which, uint64_t real, uint64_t effective,
	uint64_t saved)
{
	assert(effective == 33 && saved == 44);
	return signal_call64(which, real, 17);
}
int64_t credentials64_set_groups(uint64_t count, const void *input)
{
	return signal_call64(count, (uintptr_t) input, 18);
}
static uintptr_t thread_flag64;
void process64_thread_exit64(uintptr_t flag) { thread_flag64 = flag; }
int64_t job64_setpgid(int64_t pid, int64_t pgid)
{
	return signal_call64((uint64_t) pid, (uint64_t) pgid, 4);
}
int64_t job64_getpgid(int64_t pid) { return signal_call64((uint64_t) pid, 0, 5); }
int64_t job64_setsid(void) { return signal_call64(0, 0, 6); }
int64_t job64_getsid(int64_t pid) { return signal_call64((uint64_t) pid, 0, 7); }
int signal64_send_group(uint32_t pgid, unsigned int number)
{
	(void) pgid; (void) number;
	return 0;
}
int signal64_background(const struct PROCESS64 *target, unsigned int number)
{
	assert(target == current);
	return -(int) number;
}
int job64_check_group(uint64_t pgid, uint32_t sid) { return pgid == sid ? 0 : -1; }
void signal64_send_thread(struct PROCESS_THREAD64 *target, unsigned int number)
{
	assert(irq_off64 && target == &current->thread);
	sent64 = (int) number;
}
void signal64_interrupted(uint64_t number, uint64_t argument)
{
	interrupted64[0] = number; interrupted64[1] = argument;
}
int process64_signal_user64(uint64_t number, void *frame, void *fp)
{
	(void) number; (void) frame; (void) fp; return -38;
}
int process64_set_tls64(uintptr_t pointer) { (void) pointer; return -38; }

int address_space_pin64(struct ADDRESS_SPACE64 *space)
{
	assert(space == (struct ADDRESS_SPACE64 *) (void *) &space_token64);
	if (pin_failure64) { return -16; }
	pins64++;
	return 0;
}

int address_space_unpin64(struct ADDRESS_SPACE64 *space)
{
	assert(space == (struct ADDRESS_SPACE64 *) (void *) &space_token64 && pins64 > 0);
	pins64--;
	return 0;
}

struct PROCESS64 *process64_current(void)
{
	return current;
}

void process64_exit_current(int status)
{
	process.exited = 1;
	process.exit_status = status;
}

int process64_user_range_valid(const void *ptr, size_t size)
{
	uintptr_t p = (uintptr_t) ptr;
	uintptr_t base = (uintptr_t) user_buffer;

	return ptr != NULL && p >= base && p - base <= user_limit &&
		size <= user_limit - (p - base);
}

int process64_user_write_valid(void *ptr, size_t size)
{
	return !readonly64 && process64_user_range_valid(ptr, size);
}

int address_space_query64(const struct ADDRESS_SPACE64 *space, uintptr_t address,
	struct USER_PAGE64 *page)
{
	assert(space == (struct ADDRESS_SPACE64 *) (void *) &space_token64 && pins64 > 0);
	if (!process64_user_range_valid((void *) address, 1)) { return -14; }
	page->kernel_address = address;
	page->permissions = USER_READ64 | (readonly64 ? 0 : USER_WRITE64);
	page->born = 0;
	return 0;
}
uint64_t address_space_serial64(const struct ADDRESS_SPACE64 *space) { (void) space; return 0; }

void *process64_io_buffer(size_t size)
{
	return io_failure64 || size > sizeof(snapshot64) ? NULL : snapshot64;
}


static void capture_name64(char *dst, const char *name)
{
	size_t i;

	if (process64_user_range_valid(name, 1) != 0) {
		name_error = 1;
	}
	for (i = 0; i < FD64_NAME_MAX; i++) {
		dst[i] = name[i];
		if (dst[i] == '\0') {
			return;
		}
	}
	name_error = 1;
	dst[FD64_NAME_MAX - 1] = '\0';
}

int fd64_open(struct FDHANDLE64 *fh, const char *name)
{
	assert(!irq_off64);
	if (opening_process64 != NULL) {
		assert(!opening_process64->files[opening_fd64].used && fh->pos == 0);
	}
	capture_name64(opened_name, name);
	opened_name_pointer = (uintptr_t) name;
	open_calls++;
	fh->pos = 0;
	/* Simulate a task changing its path while fd64_open waits on the mutex. */
	if (mutate_user_name != 0) {
		memset(user_buffer, 'x', FD64_NAME_MAX);
	}
	return open_result;
}

int fd64_create(struct FDHANDLE64 *fh, const char *name)
{
	assert(!irq_off64);
	if (opening_process64 != NULL) {
		assert(!opening_process64->files[opening_fd64].used);
	}
	(void) fh;
	capture_name64(created_name, name);
	created_name_pointer = (uintptr_t) name;
	create_calls++;
	return create_result;
}

int fd64_truncate(struct FDHANDLE64 *fh, uint32_t size)
{
	assert(!irq_off64);
	if (opening_process64 != NULL) {
		assert(!opening_process64->files[opening_fd64].used);
	}
	(void) fh;
	if (size != 0) {
		abi_error = 1;
	}
	truncate_calls++;
	return truncate_result;
}

static const struct FDHANDLE64 *io_handle64;
int64_t fd64_write_checked(struct FDHANDLE64 *fh, const void *src, size_t size)
{
	assert(held_mutex64 != NULL);
	io_handle64 = fh;
	if ((const void *) src != snapshot64) { abi_error = 1; }
	write_calls++;
	return io_result < 0 || (uint64_t) io_result < size ? io_result : (int64_t) size;
}

/* Mirrors the checked FAT contract: range errors before backend work, and a
 * failed seek leaves the handle untouched.
 */
int64_t fd64_seek_checked(struct FDHANDLE64 *fh, int64_t offset, int whence)
{
	int64_t base = whence == 0 ? 0 : (whence == 1 ? fh->pos : fh->info.size);

	assert(held_mutex64 != NULL);
	if (offset < -base) { return -22; }
	if (offset > (int64_t) fh->info.size - base) { return -95; }
	seek_calls++;
	last_offset = offset;
	last_whence = whence;
	if (seek_result != 0) { return -5; }
	if (seek_mutate64) {
		fh->pos = (uint32_t) (base + offset);
		fh->cluster++;
	}
	return fh->pos;
}

static int checked_error64, checked_calls64, sync_calls64;
static uint64_t stat_identity64;
static uint32_t stat_flags64;
static uint16_t stat_date64, stat_time64;
int fd64_stat_checked(struct FDHANDLE64 *fh, const char *name, struct FILE_INFO64 *info)
{
	assert(pins64 > 0);
	if (fh != NULL) { assert(held_mutex64 != NULL && name == NULL); }
	if (name != NULL) { capture_name64(opened_name, name); }
	checked_calls64++;
	if (checked_error64) { return checked_error64; }
	memset(info, 0, sizeof(*info)); info->size64 = 123; info->identity64 = stat_identity64;
	info->flags64 = stat_flags64; info->date64 = stat_date64; info->time64 = stat_time64;
	return 0;
}
static unsigned int opened_flags64;
int fd64_open_checked(struct FDHANDLE64 *fh, const char *name, unsigned int flags)
{
	opened_flags64 = flags;
	assert(!irq_off64);
	if (opening_process64 != NULL) {
		assert(!opening_process64->files[opening_fd64].used);
		assert(fh->pos == 0);
		fh->pos = 11; /* Even a failed backend may have changed its handle. */
	}
	capture_name64(opened_name, name); checked_calls64++;
	return checked_error64;
}
/* vfs_chdir64() has its own host test; this stub models its contract. */
static struct VFS_NODE64 cwd_node64;
static int chdir_error64, chdir_calls64;
void vfs_node_get64(struct VFS_NODE64 *node) { node->references++; }
void vfs_node_put64(struct VFS_NODE64 *node) { assert(node->references > 0); node->references--; }
int vfs_node_same64(const struct VFS_NODE64 *a, const struct VFS_NODE64 *b) { return a == b; }
int vfs_chdir64(struct VFS_NODE64 **cwd, char *cwd_path, const char *text)
{
	assert(cwd == &process.cwd && cwd_path == process.cwd_path && !irq_off64);
	capture_name64(opened_name, text);
	chdir_calls64++;
	if (chdir_error64) { return chdir_error64; }
	if (*cwd != NULL) { vfs_node_put64(*cwd); }
	cwd_node64.references++;
	*cwd = &cwd_node64;
	memcpy(cwd_path, "/sub", 5);
	return 0;
}

/* vfs_change_path64() is covered by ext2_64_host; this records the call. */
static unsigned int change_op64, change_mode64;
static char change_target64[FD64_NAME_MAX];
static int change_calls64, change_error64;
int vfs_change_path64(struct VFS_NODE64 *cwd, unsigned int op, const char *text,
	const char *target)
{
	assert(cwd == process.cwd && !irq_off64);
	capture_name64(opened_name, text);
	change_target64[0] = '\0';
	if (target != NULL) { capture_name64(change_target64, target); }
	change_op64 = op & 0xffff;
	change_mode64 = op >> 16;
	change_calls64++;
	return change_error64;
}

/* UNIX paths reach FAT through the VFS; the bridge contract is unchanged,
 * so these forward to the FAT stubs and count which layer was used.
 */
static int vfs_opens64, vfs_stats64, node_open64;
static unsigned int opened_mode64;
/* node_open64 makes the next opens node-backed, as tmpfs does. */
static struct VFS_NODE64 file_node64;
static void (*opening64)(void);
int vfs_open_path64(struct VFS_NODE64 *cwd, struct UNIX_FILE64 *file, const char *path,
	unsigned int flags)
{
	assert(cwd == process.cwd && file->references == 1 && file->node == NULL);
	vfs_opens64++;
	if (opening64 != NULL) { opening64(); }
	int status = fd64_open_checked(&file->handle, path, flags & 0xffff);

	opened_mode64 = flags >> 16;
	if (status == 0 && node_open64) {
		vfs_node_get64(&file_node64);
		file->node = &file_node64;
	}
	return status;
}
static struct VFS_ATTR64 stat_attr64;
int vfs_stat_path64(struct VFS_NODE64 *cwd, const char *path, struct FILE_INFO64 *info,
	struct VFS_ATTR64 *attr)
{
	assert(cwd == process.cwd);
	vfs_stats64++;
	*attr = stat_attr64;
	/* ACCESS has no output to pin. */
	int pinned = pins64, status;

	pins64 = 1;
	status = fd64_stat_checked(NULL, path, info);
	pins64 = pinned;
	return status;
}

/* The rules are the VFS fixtures' business; these record what is asked. */
static uint32_t attr_args64[3];
static int real_ids64;
int vfs_change_attr64(struct VFS_NODE64 *node, uint32_t mode, uint32_t uid, uint32_t gid)
{
	assert(node == &file_node64);
	attr_args64[0] = mode; attr_args64[1] = uid; attr_args64[2] = gid;
	return -1;
}
int vfs_change_attr_path64(struct VFS_NODE64 *cwd, const char *text, uint32_t mode,
	uint32_t uid, uint32_t gid)
{
	assert(cwd == process.cwd);
	capture_name64(opened_name, text);
	return vfs_change_attr64(&file_node64, mode, uid, gid);
}
void vfs_attr_new64(struct VFS_ATTR64 *attr, const struct VFS_ATTR64 *dir, uint32_t mode)
{
	(void) dir;
	*attr = (struct VFS_ATTR64) {.mode = mode};
}
void credentials64_use_real64(void) { real_ids64++; }
int vfs_permit64(const struct VFS_ATTR64 *attr, unsigned int want)
{
	attr_args64[0] = attr->mode; attr_args64[1] = attr->uid; attr_args64[2] = want;
	return -13;
}
int64_t fd64_read_checked(struct FDHANDLE64 *fh, void *dst, size_t size)
{
	assert(pins64 > 0);
	assert(held_mutex64 != NULL);
	io_handle64 = fh;
	if ((void *) dst != snapshot64) { abi_error = 1; }
	memset(dst, 0x7c, size);
	checked_calls64++; return checked_error64 ? checked_error64 : 7;
}
int fd64_sync(void) { sync_calls64++; return checked_error64 ? -1 : 3; }
static int fsync_calls64, sync_volume_calls64;
int fd64_fsync_checked(struct FDHANDLE64 *fh)
{
	assert(!irq_off64);
	if (fh == NULL) { sync_volume_calls64++; }
	else { assert(held_mutex64 != NULL); fsync_calls64++; }
	return checked_error64;
}
static int truncate_checked_calls64, truncate_error64, truncate_by_path64;
static int64_t truncate_size64;
int fd64_truncate_checked(struct FDHANDLE64 *fh, int64_t size)
{
	(void) fh;
	/* FTRUNCATE holds the OFD mutex; path TRUNCATE has no OFD to lock. */
	assert((truncate_by_path64 ? held_mutex64 == NULL : held_mutex64 != NULL) && !irq_off64);
	truncate_checked_calls64++;
	truncate_size64 = size;
	return truncate_error64 ? truncate_error64 : checked_error64;
}

void console64_write_con(struct CONSOLE64 *con, const char *src, uint64_t len)
{
	if ((const void *) src != snapshot64) { abi_error = 1; }
	(void) len;
	if (con != process.console) {
		abi_error = 1;
	}
	console_writes++;
}

uint64_t console64_read_con(struct CONSOLE64 *con, char *dst, uint64_t len)
{
	assert(pins64 > 0);
	if ((void *) dst != snapshot64) { abi_error = 1; }
	if (console_read_result > 0 && (uint64_t) console_read_result <= len) {
		memset(dst, 0x5a, (size_t) console_read_result);
	}
	if (con != process.console) {
		abi_error = 1;
	}
	console_reads++;
	return (uint64_t) console_read_result;
}

void console64_set_raw(int on)
{
	mode_calls++;
	raw_mode = on;
}

int console64_is_raw(void)
{
	return raw_mode;
}

uint64_t console64_read_key(void)
{
	return key_event;
}

uint64_t console64_size(void)
{
	return screen_size;
}

void console64_move(uint32_t row, uint32_t col)
{
	move_calls++;
	last_row = row;
	last_col = col;
}

void console64_clear_cells(uint32_t row, uint32_t col, uint32_t rows, uint32_t cols)
{
	clear_calls++;
	last_row = row;
	last_col = col;
	last_rows = rows;
	last_cols = cols;
}

void console64_set_attr(uint8_t fg, uint8_t bg)
{
	attr_calls++;
	last_fg = fg;
	last_bg = bg;
}

void console64_flush(void)
{
	flush_calls++;
}

int console64_cursor_con(struct CONSOLE64 *con, int visible, unsigned int cells)
{
	CHECK64(con == process.console);
	CHECK64(visible == 0 || visible == 1);
	CHECK64(cells == 1 || cells == 2);
	return -16; /* Verify signed error propagation from the owning console. */
}

int64_t console64_input_mode_con(struct CONSOLE64 *con)
{
	if (con != process.console) { abi_error = 1; }
	return ((uint64_t) UINT32_MAX << 1) | 1U;
}

uint64_t arch64_timer_ticks(void)
{
	return timerctl64.count;
}

static uint64_t call64(uint64_t nr, uint64_t a0, uint64_t a1, uint64_t a2,
	uint64_t a3, uint64_t a4)
{
	struct INTERRUPT_FRAME64 frame = {
		.rax = nr, .rdi = a0, .rsi = a1, .rdx = a2,
		.r10 = a3, .r8 = a4, .r9 = 0x12345678,
	};
	struct INTERRUPT_FRAME64 original = frame;

	last_action = syscall_handler64(&frame);
	assert(pins64 == 0);
	original.rax = frame.rax;
	if (memcmp(&frame, &original, sizeof frame) != 0) {
		abi_error = 1;
	}
	return frame.rax;
}

static void reset64(void)
{
	process_files_close64(&process, 0);
	memset(&process, 0, sizeof process);
	process.memory = &process.images[0];
	process.thread.process = &process;
	assert(pins64 == 0);
	pin_failure64 = 0;
	process.memory->space = (struct ADDRESS_SPACE64 *) (void *) &space_token64;
	memset(user_buffer, 0, sizeof user_buffer);
	memcpy(user_buffer, "app.txt", 8);
	current = &process;
	user_limit = sizeof user_buffer;
	readonly64 = io_failure64 = 0;
	checked_error64 = checked_calls64 = sync_calls64 = 0;
	stat_identity64 = 0x200000040UL;
	stat_flags64 = 0;
	stat_date64 = stat_time64 = 0;
	abi_error = 0;
	mutate_user_name = 0;
	name_error = 0;
	opened_name[0] = created_name[0] = '\0';
	opened_name_pointer = created_name_pointer = 0;
	process.console = (struct CONSOLE64 *) (void *) &console_token;
	assert(process_file_stdio64(&process, process.console) == 0);
	process.memory->heap.base = (uintptr_t) user_buffer;
	process.memory->heap.size = sizeof user_buffer;
	process.memory->heap_next = process.memory->heap.base;
	open_result = 1;
	create_result = 1;
	truncate_result = 0;
	seek_result = 0;
	seek_mutate64 = 0;
	open_calls = create_calls = truncate_calls = 0;
	write_calls = seek_calls = 0;
	console_reads = console_writes = 0;
	io_result = 3;
	console_read_result = 3;
	raw_mode = 0;
	mode_calls = move_calls = clear_calls = attr_calls = flush_calls = 0;
	screen_size = 80U | (25ULL << 16) | (0x87654321ULL << 32);
	key_event = 0x0101000041ULL;
}

static int test_open64(void)
{
	uint64_t path = (uintptr_t) user_buffer;
	uint64_t flags;
	size_t i;
	uint64_t invalid[] = {4, 1ULL << 32, (1ULL << 32) | O_CREAT, UINT64_MAX};

	for (flags = 0; flags <= (O_CREAT | O_TRUNC); flags++) {
		reset64();
		CHECK64(call64(SYS_OPEN, path, flags, 0, 0, 0) == 3);
		CHECK64(process.files[3].used == 1 && open_calls == 1);
		CHECK64(process.files[3].shared && process.files[3].shared->references == 1);
		CHECK64(create_calls == 0);
		CHECK64(truncate_calls == ((flags & O_TRUNC) != 0));
		CHECK64(name_error == 0 && strcmp(opened_name, "app.txt") == 0);
	}
	for (i = 0; i < sizeof invalid / sizeof invalid[0]; i++) {
		reset64();
		CHECK64(call64(SYS_OPEN, path, invalid[i], 0, 0, 0) == ERROR64);
		CHECK64(open_calls == 0 && create_calls == 0 && truncate_calls == 0);
		CHECK64(process.files[3].used == 0);
	}
	reset64();
	open_result = 0;
	CHECK64(call64(SYS_OPEN, path, 0, 0, 0, 0) == (uint64_t) -2);
	CHECK64(call64(SYS_OPEN, path, O_CREAT, 0, 0, 0) == 3);
	CHECK64(create_calls == 1 && truncate_calls == 0);
	reset64();
	open_result = create_result = 0;
	CHECK64(call64(SYS_OPEN, path, O_CREAT, 0, 0, 0) == (uint64_t) -2);
	CHECK64(process.files[3].used == 0);
	reset64();
	truncate_result = -1;
	CHECK64(call64(SYS_OPEN, path, O_TRUNC, 0, 0, 0) == (uint64_t) -2);
	CHECK64(process.files[3].used == 0);
	reset64();
	for (i = 3; i < PROCESS64_MAX_FILES; i++) {
		process.files[i].used = 1;
	}
	CHECK64(call64(SYS_OPEN, path, 0, 0, 0, 0) == (uint64_t) -3);
	CHECK64(open_calls == 0);
	reset64();
	memset(user_buffer, 'x', FD64_NAME_MAX);
	CHECK64(call64(SYS_OPEN, path, 0, 0, 0, 0) == ERROR64);
	CHECK64(call64(SYS_OPEN, 0, 0, 0, 0, 0) == ERROR64);
	CHECK64(open_calls == 0);
	return 0;
}

static int test_name_snapshot64(void)
{
	uint64_t path = (uintptr_t) user_buffer;
	size_t i;
	static const char *const invalid_utf8[] = {
		"\x80", "\xc0\x80", "\xc2", "\xe2\x82", "\xf0\x9f\x92",
		"\xe2(\xa1", "\xe0\x80\x80", "\xed\xa0\x80",
		"\xf0\x80\x80\x80", "\xf4\x90\x80\x80", "\xf5\x80\x80\x80",
	};
	static const char *const valid_utf8[] = {
		"한글.txt", "\xc2\x80", "\xe0\xa0\x80", "\xed\x9f\xbf",
		"\xee\x80\x80", "\xf0\x90\x80\x80", "\xf4\x8f\xbf\xbf",
	};

	reset64();
	open_result = 0;
	mutate_user_name = 1;
	CHECK64(call64(SYS_OPEN, path, O_CREAT, 0, 0, 0) == 3);
	CHECK64(open_calls == 1 && create_calls == 1 && name_error == 0);
	CHECK64(strcmp(opened_name, "app.txt") == 0);
	CHECK64(strcmp(created_name, "app.txt") == 0);
	CHECK64(opened_name_pointer == created_name_pointer);
	CHECK64(opened_name_pointer != (uintptr_t) user_buffer);
	CHECK64(user_buffer[0] == 'x' && user_buffer[7] == 'x');
	reset64();
	mutate_user_name = 1;
	CHECK64(call64(SYS_OPEN, path, O_TRUNC, 0, 0, 0) == 3);
	CHECK64(truncate_calls == 1 && name_error == 0);
	CHECK64(strcmp(opened_name, "app.txt") == 0);
	reset64();
	memset(user_buffer, 'x', FD64_NAME_MAX - 1);
	user_buffer[FD64_NAME_MAX - 1] = 0;
	user_limit = FD64_NAME_MAX;
	CHECK64(call64(SYS_OPEN, path, 0, 0, 0, 0) == 3);
	CHECK64(strlen(opened_name) == FD64_NAME_MAX - 1 && name_error == 0);
	reset64();
	user_limit = 8;
	CHECK64(call64(SYS_OPEN, path, 0, 0, 0, 0) == 3);
	CHECK64(strcmp(opened_name, "app.txt") == 0 && name_error == 0);
	reset64();
	user_limit = 7;
	CHECK64(call64(SYS_OPEN, path, O_CREAT, 0, 0, 0) == ERROR64);
	CHECK64(open_calls == 0 && create_calls == 0);
	reset64();
	CHECK64(call64(SYS_OPEN, UINTPTR_MAX, O_CREAT, 0, 0, 0) == ERROR64);
	CHECK64(open_calls == 0 && create_calls == 0);
	/* A lead byte followed by NUL at the range end must not reach UTF-16. */
	reset64();
	user_buffer[sizeof user_buffer - 2] = 0xe2;
	user_buffer[sizeof user_buffer - 1] = 0;
	CHECK64(call64(SYS_OPEN, path + sizeof user_buffer - 2,
		O_CREAT, 0, 0, 0) == ERROR64);
	CHECK64(open_calls == 0 && create_calls == 0);
	for (i = 0; i < sizeof invalid_utf8 / sizeof invalid_utf8[0]; i++) {
		reset64();
		memcpy(user_buffer, invalid_utf8[i], strlen(invalid_utf8[i]) + 1);
		CHECK64(call64(SYS_OPEN, path, O_CREAT, 0, 0, 0) == ERROR64);
		CHECK64(open_calls == 0 && create_calls == 0 && process.files[3].used == 0);
	}
	for (i = 0; i < sizeof valid_utf8 / sizeof valid_utf8[0]; i++) {
		reset64();
		memcpy(user_buffer, valid_utf8[i], strlen(valid_utf8[i]) + 1);
		CHECK64(call64(SYS_OPEN, path, 0, 0, 0, 0) == 3);
		CHECK64(strcmp(opened_name, valid_utf8[i]) == 0 && name_error == 0);
	}
	return 0;
}

static int test_files64(void)
{
	uint64_t buffer = (uintptr_t) user_buffer;
	uint64_t invalid[] = {0, 1, 2, 4, PROCESS64_MAX_FILES, 1ULL << 32, UINT64_MAX};
	size_t i;

	reset64();
	CHECK64(call64(SYS_OPEN, buffer, 0, 0, 0, 0) == 3);
	CHECK64(call64(SYS_READ, 0, buffer, 8, 0, 0) == 3);
	CHECK64(call64(SYS_WRITE, 1, buffer, 8, 0, 0) == 8);
	CHECK64(call64(SYS_WRITE, 2, buffer, 8, 0, 0) == 8);
	CHECK64(console_reads == 1 && console_writes == 2);
	/* Legacy reads report every non-EIO failure, including console EINTR, as -1. */
	console_read_result = -2;
	CHECK64(call64(SYS_READ, 0, buffer, 8, 0, 0) == ERROR64);
	CHECK64(call64(SYS_WRITE, 0, buffer, 8, 0, 0) == ERROR64);
	CHECK64(call64(SYS_READ, 1, buffer, 8, 0, 0) == ERROR64);
	CHECK64(call64(SYS_READ, 2, buffer, 8, 0, 0) == ERROR64);
	CHECK64(call64(SYS_READ, 3, buffer, 8, 0, 0) == 7);
	/* A failed FAT read keeps the legacy zero count; other errors are -1. */
	checked_error64 = -5;
	CHECK64(call64(SYS_READ, 3, buffer, 8, 0, 0) == 0);
	checked_error64 = -22;
	CHECK64(call64(SYS_READ, 3, buffer, 8, 0, 0) == ERROR64);
	checked_error64 = 0;
	CHECK64(call64(SYS_WRITE, 3, buffer, 8, 0, 0) == 3);
	/* Checked FAT failures keep the legacy zero-count result. */
	const int64_t backend_errors[] = {-5, -27, -28, -30};

	for (i = 0; i < sizeof backend_errors / sizeof backend_errors[0]; i++) {
		io_result = backend_errors[i];
		CHECK64(call64(SYS_WRITE, 3, buffer, 8, 0, 0) == 0);
	}
	io_result = 3;
	process.files[3].shared->handle.info.size = 100;
	CHECK64(call64(SYS_SEEK, 3, (uint64_t) -17, 2, 0, 0) == 0);
	CHECK64(last_offset == -17 && last_whence == 2 && seek_calls == 1);
	/* Legacy seek failures stay -1; out-of-range offsets never reach FAT. */
	CHECK64(call64(SYS_SEEK, 3, 101, 0, 0, 0) == ERROR64);
	seek_result = -1;
	CHECK64(call64(SYS_SEEK, 3, 1, 0, 0, 0) == ERROR64);
	seek_result = 0;
	CHECK64(call64(SYS_SEEK, 3, 0, (1ULL << 32) | 1, 0, 0) == ERROR64);
	CHECK64(call64(SYS_SEEK, 3, 0, 3, 0, 0) == ERROR64);
	CHECK64(seek_calls == 2 && held_mutex64 == NULL);
	for (i = 0; i < sizeof invalid / sizeof invalid[0]; i++) {
		CHECK64(call64(SYS_SEEK, invalid[i], 0, 0, 0, 0) == ERROR64);
		CHECK64(call64(SYS_CLOSE, invalid[i], 0, 0, 0, 0) == ERROR64);
		if (invalid[i] >= 4) {
			CHECK64(call64(SYS_READ, invalid[i], buffer, 8, 0, 0) == ERROR64);
			CHECK64(call64(SYS_WRITE, invalid[i], buffer, 8, 0, 0) == ERROR64);
		}
	}
	CHECK64(checked_calls64 == 3 && write_calls == 5 && seek_calls == 2);
	CHECK64(call64(SYS_READ, 3, 0, 8, 0, 0) == ERROR64);
	CHECK64(call64(SYS_WRITE, 3, buffer, UINT64_MAX, 0, 0) == ERROR64);
	CHECK64(checked_calls64 == 3 && write_calls == 5);
	CHECK64(call64(SYS_CLOSE, 3, 0, 0, 0, 0) == 0);
	CHECK64(call64(SYS_CLOSE, 3, 0, 0, 0, 0) == ERROR64);
	CHECK64(call64(SYS_READ, 3, buffer, 8, 0, 0) == ERROR64);
	CHECK64(call64(SYS_WRITE, 3, buffer, 8, 0, 0) == ERROR64);
	CHECK64(process.files[0].used == 1 && checked_calls64 == 3 && write_calls == 5);
	return 0;
}

static int test_tty64(void)
{
	uint64_t bad[] = {25, 80, 1ULL << 32, UINT64_MAX};
	size_t i;

	reset64();
	CHECK64(call64(SYS_TTY, TTY_SIZE, 0, 0, 0, 0) == screen_size);
	CHECK64(call64(SYS_TTY, TTY_READKEY, 0, 0, 0, 0) == ERROR64);
	CHECK64(call64(SYS_TTY, TTY_MODE, 1, 0, 0, 0) == 0);
	CHECK64(call64(SYS_TTY, TTY_READKEY, 0, 0, 0, 0) == key_event);
	CHECK64(call64(SYS_TTY, TTY_MODE, (1ULL << 32) | 1, 0, 0, 0) == ERROR64);
	CHECK64(call64(SYS_TTY, TTY_MODE, 2, 0, 0, 0) == ERROR64);
	CHECK64(mode_calls == 1 && raw_mode == 1);
	CHECK64(call64(SYS_TTY, TTY_MOVE, 24, 79, 0, 0) == 0);
	CHECK64(move_calls == 1 && last_row == 24 && last_col == 79);
	for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
		CHECK64(call64(SYS_TTY, TTY_MOVE, bad[i], 0, 0, 0) == ERROR64);
	}
	CHECK64(call64(SYS_TTY, TTY_MOVE, 0, 80, 0, 0) == ERROR64);
	CHECK64(call64(SYS_TTY, TTY_MOVE, 0, 1ULL << 32, 0, 0) == ERROR64);
	CHECK64(move_calls == 1);
	CHECK64(call64(SYS_TTY, TTY_CLEAR, 0, 0, 25, 80) == 0);
	CHECK64(last_rows == 25 && last_cols == 80);
	CHECK64(call64(SYS_TTY, TTY_CLEAR, 24, 79, 1, 1) == 0);
	CHECK64(last_row == 24 && last_col == 79 && last_rows == 1 && last_cols == 1);
	CHECK64(call64(SYS_TTY, TTY_CLEAR, 1, 1, 0, 0) == 0);
	CHECK64(clear_calls == 2);
	CHECK64(call64(SYS_TTY, TTY_CLEAR, 25, 0, 0, 0) == ERROR64);
	CHECK64(call64(SYS_TTY, TTY_CLEAR, 24, 79, 2, 1) == ERROR64);
	CHECK64(call64(SYS_TTY, TTY_CLEAR, 24, 79, 1, 2) == ERROR64);
	CHECK64(call64(SYS_TTY, TTY_CLEAR, 0, 0, UINT64_MAX, 1) == ERROR64);
	CHECK64(call64(SYS_TTY, TTY_CLEAR, 0, 0, 1, (1ULL << 32) | 1) == ERROR64);
	CHECK64(clear_calls == 2);
	CHECK64(call64(SYS_TTY, TTY_ATTR, 255, 0, 0, 0) == 0);
	CHECK64(last_fg == 255 && last_bg == 0);
	CHECK64(call64(SYS_TTY, TTY_ATTR, 256, 0, 0, 0) == ERROR64);
	CHECK64(call64(SYS_TTY, TTY_ATTR, 0, (1ULL << 32) | 7, 0, 0) == ERROR64);
	CHECK64(attr_calls == 1);
	CHECK64(call64(SYS_TTY, TTY_FLUSH, 0, 0, 0, 0) == 0 && flush_calls == 1);
	CHECK64(call64(SYS_TTY, (1ULL << 32) | TTY_FLUSH, 0, 0, 0, 0) == ERROR64);
	CHECK64(flush_calls == 1);
	CHECK64(call64(SYS_TTY, TTY_INPUT_MODE, 0, 0, 0, 0) == 0x1ffffffffULL);
	CHECK64(call64(SYS_TTY, TTY_CURSOR, 1, 2, 0, 0) == (uint64_t) -16);
	CHECK64(call64(SYS_TTY, TTY_CURSOR, 0, 1, 0, 0) == (uint64_t) -16);
	CHECK64(call64(SYS_TTY, TTY_CURSOR, 2, 1, 0, 0) == (uint64_t) -22);
	CHECK64(call64(SYS_TTY, TTY_CURSOR, 1, 0, 0, 0) == (uint64_t) -22);
	CHECK64(call64(SYS_TTY, TTY_CURSOR, 1, 3, 0, 0) == (uint64_t) -22);
	CHECK64(call64(SYS_TTY, TTY_CURSOR, UINT64_MAX, 1, 0, 0) == (uint64_t) -22);
	CHECK64(call64(SYS_TTY, TTY_CURSOR, 1, (1ULL << 32) | 1, 0, 0) == (uint64_t) -22);
	screen_size = 0;
	CHECK64(call64(SYS_TTY, TTY_MOVE, 0, 0, 0, 0) == ERROR64);
	CHECK64(call64(SYS_TTY, TTY_CLEAR, 0, 0, 0, 0) == ERROR64);
	process.console = NULL;
	CHECK64(call64(SYS_TTY, TTY_INPUT_MODE, 0, 0, 0, 0) == (uint64_t) -22);
	CHECK64(call64(SYS_TTY, TTY_CURSOR, 1, 1, 0, 0) == (uint64_t) -22);
	CHECK64(call64(SYS_TTY, TTY_MODE, 0, 0, 0, 0) == ERROR64);
	CHECK64(call64(SYS_TTY, TTY_FLUSH, 0, 0, 0, 0) == ERROR64);
	CHECK64(mode_calls == 1 && flush_calls == 1);
	return 0;
}

static int test_dispatch_and_heap64(void)
{
	uintptr_t base = (uintptr_t) user_buffer;

	reset64();
	CHECK64(syscall_handler64(NULL) == 0);
	CHECK64(call64(0, 0, 0, 0, 0, 0) == ERROR64 && last_action == 0);
	CHECK64(call64((1ULL << 32) | SYS_EXIT, 0, 0, 0, 0, 0) == ERROR64);
	CHECK64(process.exited == 0);
	timerctl64.count = 0xfedcba9876543210ULL;
	CHECK64(call64(SYS_TICKS, 0, 0, 0, 0, 0) == timerctl64.count);
	CHECK64(call64(SYS_EXIT, 37, 0, 0, 0, 0) == SYS_EXIT && last_action == 1);
	CHECK64(process.exited == 1 && process.exit_status == 37);
	process.memory->heap.size = 32;
	CHECK64(call64(SYS_ALLOC, 1, 0, 0, 0, 0) == base);
	CHECK64(process.memory->heap_next == base + 16);
	CHECK64(call64(SYS_ALLOC, 0, 0, 0, 0, 0) == 0);
	CHECK64(call64(SYS_ALLOC, UINT64_MAX, 0, 0, 0, 0) == 0);
	CHECK64(call64(SYS_ALLOC, 17, 0, 0, 0, 0) == 0);
	CHECK64(process.memory->heap_next == base + 16);
	CHECK64(call64(SYS_ALLOC, 16, 0, 0, 0, 0) == base + 16);
	CHECK64(call64(SYS_FREE, base + 16, 16, 0, 0, 0) == 0);
	CHECK64(process.memory->heap_next == base + 32);
	CHECK64(call64(SYS_FREE, base + 16, 17, 0, 0, 0) == ERROR64);
	CHECK64(call64(SYS_FREE, base, UINT64_MAX, 0, 0, 0) == ERROR64);
	process.memory->heap.base = UINTPTR_MAX - 15;
	process.memory->heap_next = process.memory->heap.base;
	CHECK64(call64(SYS_ALLOC, 1, 0, 0, 0, 0) == 0);
	current = NULL;
	CHECK64(call64(SYS_EXIT, 0, 0, 0, 0, 0) == ERROR64 && last_action == 0);
	CHECK64(abi_error == 0);
	return 0;
}

static int test_checked_files64(void)
{
	reset64();
	memcpy(user_buffer, "name", 5);
	uintptr_t output = (uintptr_t) user_buffer + 161; /* Deliberately unaligned. */
	struct FILE_INFO64 info;

	CHECK64(call64(SYS_FILE, FILE_STAT64, (uintptr_t) user_buffer, output, 0, 0) == 0);
	memcpy(&info, (void *) output, sizeof(info));
	CHECK64(info.size64 == 123 && info.identity64 == 0x200000040UL);
	CHECK64(checked_calls64 == 1 && name_error == 0);
	checked_error64 = -5;
	memset((void *) output, 0xa5, sizeof(info));
	CHECK64((int64_t) call64(SYS_FILE, FILE_STAT64, (uintptr_t) user_buffer, output, 0, 0) == -5);
	CHECK64(user_buffer[161] == 0xa5);
	CHECK64((int64_t) call64(SYS_FILE, FILE_OPEN64, (uintptr_t) user_buffer, 7, 0, 0) == -5);
	CHECK64(process.files[3].used == 0);
	checked_error64 = 0;
	CHECK64((int64_t) call64(SYS_FILE, FILE_OPEN64, (uintptr_t) user_buffer, 1UL << 32, 0, 0) == -22);
	CHECK64((int64_t) call64(SYS_FILE, FILE_STAT64, (uintptr_t) user_buffer, 1, 0, 0) == -14);
	/* Legacy SYS_FILE names stay FAT-root names; only UNIX paths use the VFS. */
	int vfs_calls = vfs_opens64 + vfs_stats64;

	CHECK64(call64(SYS_FILE, FILE_OPEN64, (uintptr_t) user_buffer, 0, 0, 0) == 3);
	CHECK64(process.files[3].shared && process.files[3].shared->references == 1);
	CHECK64(vfs_opens64 + vfs_stats64 == vfs_calls);
	int before = checked_calls64;

	CHECK64(process_file_read64(NULL, snapshot64, 8) == -9);
	CHECK64(process_file_read64(&process.files[4], snapshot64, 8) == -9);
	CHECK64(process_file_read64(&process.files[3], NULL, 8) == -22);
	CHECK64(process_file_read64(&process.files[3], snapshot64, SIZE_MAX) == -22);
	mutex_error64 = -4;
	memset((void *) output, 0xa5, 8);
	CHECK64((int64_t) call64(SYS_FILE, FILE_READ64, 3, output, 8, 0) == -4);
	CHECK64(checked_calls64 == before && user_buffer[161] == 0xa5);
	CHECK64(pins64 == 0 && held_mutex64 == NULL);
	mutex_error64 = 0;
	CHECK64(call64(SYS_FILE, FILE_FSTAT64, 3, output, 0, 0) == 0);
	memcpy(&info, (void *) output, sizeof(info));
	CHECK64(info.size64 == 123 && info.identity64 == 0x200000040UL);
	before = checked_calls64;
	mutex_error64 = -4;
	CHECK64((int64_t) call64(SYS_FILE, FILE_FSTAT64, 3, output, 0, 0) == -4);
	CHECK64(checked_calls64 == before && pins64 == 0 && held_mutex64 == NULL);
	mutex_error64 = 0;
	checked_error64 = -5;
	CHECK64((int64_t) call64(SYS_FILE, FILE_FSTAT64, 3, output, 0, 0) == -5);
	CHECK64(memcmp(&info, (void *) output, sizeof(info)) == 0);
	CHECK64(pins64 == 0 && held_mutex64 == NULL);
	checked_error64 = 0;
	CHECK64((int64_t) call64(SYS_FILE, FILE_READ64, 3, output, UINT64_MAX, 0) == -22);
	CHECK64((int64_t) call64(SYS_FILE, FILE_READ64, 3, 1, 1, 0) == -14);
	memset((void *) output, 0xa5, 8);
	checked_error64 = -5;
	CHECK64((int64_t) call64(SYS_FILE, FILE_READ64, 3, output, 8, 0) == -5);
	CHECK64(pins64 == 0 && held_mutex64 == NULL && user_buffer[161] == 0xa5);
	CHECK64((int64_t) call64(SYS_FILE, FILE_SYNC64, 3, 0, 0, 0) == -5);
	checked_error64 = 0;
	CHECK64(call64(SYS_FILE, FILE_READ64, 3, output, 8, 0) == 7);
	CHECK64(call64(SYS_FILE, FILE_SYNC64, 3, 0, 0, 0) == 0 && sync_calls64 == 2);
	CHECK64((int64_t) call64(SYS_FILE, FILE_SYNC64, 3, 1, 0, 0) == -22);
	CHECK64((int64_t) call64(SYS_FILE, FILE_SYNC64, 2, 0, 0, 0) == -9);
	CHECK64((int64_t) call64(SYS_FILE, 1UL << 32, 0, 0, 0, 0) == -38);
	int calls = checked_calls64;

	pin_failure64 = 1;
	CHECK64((int64_t) call64(SYS_FILE, FILE_READ64, 3, output, 8, 0) == -14);
	CHECK64((int64_t) call64(SYS_FILE, FILE_FSTAT64, 3, output, 0, 0) == -14);
	CHECK64(checked_calls64 == calls);
	CHECK64(call64(SYS_READ, 0, output, 8, 0, 0) == ERROR64 && console_reads == 0);
	return 0;
}

static int test_copy_boundary64(void)
{
	uintptr_t buffer = (uintptr_t) user_buffer;
	struct FILE_INFO64 info;

	reset64();
	CHECK64(call64(SYS_OPEN, buffer, 0, 0, 0, 0) == 3);
	memset(user_buffer, 0xa5, sizeof(user_buffer));
	readonly64 = 1;
	CHECK64(call64(SYS_READ, 0, buffer, 8, 0, 0) == ERROR64);
	CHECK64(call64(SYS_READ, 3, buffer, 8, 0, 0) == ERROR64);
	CHECK64((int64_t) call64(SYS_FILE, FILE_READ64, 3, buffer, 8, 0) == -14);
	CHECK64((int64_t) call64(SYS_FILE, FILE_FSTAT64, 3, buffer, 0, 0) == -14);
	CHECK64((int64_t) call64(SYS_FILE, FILE_STAT64, buffer, buffer, 0, 0) == -14);
	CHECK64(console_reads == 0 && checked_calls64 == 0);
	CHECK64(call64(SYS_WRITE, 1, buffer, 8, 0, 0) == 8);
	CHECK64(memcmp(snapshot64, user_buffer, 8) == 0);
	readonly64 = 0;
	io_failure64 = 1;
	CHECK64(call64(SYS_READ, 3, buffer, 8, 0, 0) == ERROR64);
	CHECK64(call64(SYS_WRITE, 3, buffer, 8, 0, 0) == ERROR64);
	CHECK64((int64_t) call64(SYS_FILE, FILE_READ64, 3, buffer, 8, 0) == -12);
	CHECK64(write_calls == 0 && checked_calls64 == 0);
	io_failure64 = 0;
	checked_error64 = -5;
	CHECK64((int64_t) call64(SYS_FILE, FILE_READ64, 3, buffer, 8, 0) == -5);
	CHECK64(user_buffer[0] == 0xa5 && user_buffer[7] == 0xa5);
	checked_error64 = 0;
	CHECK64(call64(SYS_FILE, FILE_READ64, 3, buffer, 8, 0) == 7);
	CHECK64(user_buffer[0] == 0x7c && user_buffer[6] == 0x7c && user_buffer[7] == 0xa5);
	CHECK64((int64_t) call64(SYS_FILE, FILE_READ64, 3, buffer, 1, 0) == -5);
	CHECK64((int64_t) call64(SYS_FILE, FILE_FSTAT64, 3,
		buffer + user_limit - sizeof(info) + 1, 0, 0) == -14);
	CHECK64(abi_error == 0);
	return 0;
}

static int test_unix_bridge64(void)
{
	static unsigned char arena[16384];
	uintptr_t buffer = (uintptr_t) user_buffer;
	uint64_t first, second;

	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	process.pid = 42; process.parent_pid = 7;
	CHECK64(call64(UNIX64_SYS_GETPID, 0, 0, 0, 0, 0) == 42);
	CHECK64(call64(UNIX64_SYS_FREE_KIB, 0, 0, 0, 0, 0) == 2);
	taskctl64.tasks0[3].flags = 1;
	CHECK64(call64(UNIX64_SYS_TASK_COUNT, 0, 0, 0, 0, 0) == 1);
	{
		struct CONSOLE64 *saved = process.console;

		process.console = NULL;
		CHECK64(call64(UNIX64_SYS_NEW_WINDOW, 0, 0, 0, 0, 0) == (uint64_t) -25);
		process.console = (struct CONSOLE64 *) &process;
		CHECK64(call64(UNIX64_SYS_NEW_WINDOW, 0, 0, 0, 0, 0) == (uint64_t) -11);
		process.credentials.uid[UNIX64_ID_EFFECTIVE] = 42;
		CHECK64(call64(UNIX64_SYS_POWEROFF, 0, 0, 0, 0, 0) == (uint64_t) -1);
		CHECK64(shutdown_calls64 == 0);
		process.credentials.uid[UNIX64_ID_EFFECTIVE] = 0;
		CHECK64(call64(UNIX64_SYS_POWEROFF, 0, 0, 0, 0, 0) == (uint64_t) -5);
		CHECK64(shutdown_calls64 == 1);
		process.console = saved;
	}
	CHECK64(call64(UNIX64_SYS_GETPPID, 0, 0, 0, 0, 0) == 7);
	CHECK64((int64_t) call64(UNIX64_SYS_WRITE, UINT64_MAX, buffer, 1, 0, 0) == -9);
	CHECK64((int64_t) call64(UNIX64_SYS_WRITE, 1, UINT64_MAX, 1, 0, 0) == -14);
	CHECK64(call64(UNIX64_SYS_WRITE, 1, 0, 0, 0, 0) == 0);
	CHECK64(call64(UNIX64_SYS_WRITE, 1, buffer, 8, 0, 0) == 8);
	CHECK64(console_writes == 1);
	readonly64 = 1;
	CHECK64((int64_t) call64(UNIX64_SYS_READ, 0, buffer, 8, 0, 0) == -14);
	readonly64 = 0;
	CHECK64(call64(UNIX64_SYS_READ, 0, buffer, 8, 0, 0) == 3);
	CHECK64(user_buffer[0] == 0x5a && pins64 == 0);
	console_read_result = 0;
	CHECK64(call64(UNIX64_SYS_READ, 0, buffer, 8, 0, 0) == 0);
	console_read_result = -1;
	CHECK64((int64_t) call64(UNIX64_SYS_READ, 0, buffer, 8, 0, 0) == -4);
	CHECK64(pins64 == 0);
	io_failure64 = 1;
	CHECK64((int64_t) call64(UNIX64_SYS_WRITE, 1, buffer, 8, 0, 0) == -12);
	io_failure64 = 0;
	CHECK64(call64(UNIX64_SYS_ISATTY, 1, 0, 0, 0, 0) == 0);
	CHECK64(call64(UNIX64_SYS_CLOSE, 1, 0, 0, 0, 0) == 0);
	CHECK64((int64_t) call64(UNIX64_SYS_WRITE, 1, buffer, 1, 0, 0) == -9);
	CHECK64((int64_t) call64(UNIX64_SYS_CLOSE, 1, 0, 0, 0, 0) == -9);
	memcpy(user_buffer, "app.txt", 8);
	checked_error64 = -5;
	CHECK64((int64_t) call64(UNIX64_SYS_OPEN, buffer, 0, 0, 0, 0) == -5);
	CHECK64(!process.files[1].used && !process.files[3].used);
	checked_error64 = 0;
	/* UNIX open takes the lowest free FD, including a closed stdio slot. */
	CHECK64(call64(UNIX64_SYS_OPEN, buffer, 0, 0, 0, 0) == 1);
	CHECK64((int64_t) call64(UNIX64_SYS_ISATTY, 1, 0, 0, 0, 0) == -25);
	CHECK64((int64_t) call64(UNIX64_SYS_WRITE, 1, buffer, 1, 0, 0) == -9);
	CHECK64(call64(UNIX64_SYS_OPEN, buffer, UNIX64_OPEN_CLOEXEC, 0, 0, 0) == 3);
	CHECK64(process.files[3].shared && process.files[3].shared->references == 1);
	CHECK64(process.files[3].cloexec && strcmp(opened_name, "app.txt") == 0);
	CHECK64((int64_t) call64(UNIX64_SYS_OPEN, buffer, 1ULL << 32, 0, 0, 0) == -22);
	CHECK64((int64_t) call64(UNIX64_SYS_WRITE, 3, buffer, 8, 0, 0) == -9);
	CHECK64(call64(UNIX64_SYS_READ, 3, buffer, 8, 0, 0) == 7);
	memset(user_buffer, 0xa5, 8);
	int calls_before = checked_calls64;

	mutex_error64 = -4;
	CHECK64((int64_t) call64(UNIX64_SYS_READ, 3, buffer, 8, 0, 0) == -4);
	CHECK64(checked_calls64 == calls_before && user_buffer[0] == 0xa5);
	CHECK64(pins64 == 0 && held_mutex64 == NULL);
	mutex_error64 = 0;
	checked_error64 = -5;
	CHECK64((int64_t) call64(UNIX64_SYS_READ, 3, buffer, 8, 0, 0) == -5);
	CHECK64(user_buffer[0] == 0xa5 && pins64 == 0);
	CHECK64(held_mutex64 == NULL);
	CHECK64((int64_t) call64(UNIX64_SYS_ISATTY, 3, 0, 0, 0, 0) == -25);
	CHECK64(call64(UNIX64_SYS_CLOSE, 3, 0, 0, 0, 0) == 0);
	CHECK64(!process.files[3].used && !process.files[3].cloexec);
	CHECK64(abi_error == 0);
	process.memory->heap.base = 0x100000000UL;
	process.memory->heap.size = sizeof(arena);
	process.memory->heap_backing = (uintptr_t) arena;
	memset(arena, 0xa5, sizeof(arena));
	CHECK64((int64_t) call64(UNIX64_SYS_ANON_ALLOC, UINT64_MAX, 0, 0, 0, 0) == -22);
	CHECK64((int64_t) call64(UNIX64_SYS_ANON_ALLOC, 0, 0, 0, 0, 0) == -22);
	first = call64(UNIX64_SYS_ANON_ALLOC, 8192, 0, 0, 0, 0);
	second = call64(UNIX64_SYS_ANON_ALLOC, 8192, 0, 0, 0, 0);
	CHECK64(first == 0x100000000UL && second == first + 8192);
	for (size_t i = 0; i < sizeof(arena); i++) { CHECK64(arena[i] == 0); }
	CHECK64((int64_t) call64(UNIX64_SYS_ANON_ALLOC, 4096, 0, 0, 0, 0) == -12);
	CHECK64((int64_t) call64(UNIX64_SYS_ANON_FREE, first + 4096, 4096, 0, 0, 0) == -22);
	CHECK64((int64_t) call64(UNIX64_SYS_ANON_FREE, first, 4096, 0, 0, 0) == -22);
	CHECK64(call64(UNIX64_SYS_ANON_FREE, first, 8192, 0, 0, 0) == 0);
	CHECK64((int64_t) call64(UNIX64_SYS_ANON_FREE, first, 8192, 0, 0, 0) == -22);
	memset(arena, 0x7b, sizeof(arena));
	CHECK64(call64(UNIX64_SYS_ANON_ALLOC, 8192, 0, 0, 0, 0) == first);
	for (size_t i = 0; i < 8192; i++) { CHECK64(arena[i] == 0 && arena[i + 8192] == 0x7b); }
	CHECK64(call64(SYS_ALLOC, 16, 0, 0, 0, 0) == 0);
	return 0;
}

static int test_unix_wait64(void)
{
	uintptr_t word = (uintptr_t) user_buffer;
	uintptr_t timeout = word + 16;
	struct UNIX_TIMESPEC64 time = {0};
	int32_t value = 7;

	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	memcpy(user_buffer, &value, sizeof(value));
	memcpy(user_buffer + 16, &time, sizeof(time));
	CHECK64((int64_t) call64(UNIX64_SYS_FUTEX_WAIT, word + 1, 7, 0, 0, 0) == -22);
	CHECK64((int64_t) call64(UNIX64_SYS_FUTEX_WAIT, 0, 7, 0, 0, 0) == -14);
	CHECK64((int64_t) call64(UNIX64_SYS_FUTEX_WAIT, word, 6, timeout, 0, 0) == -11);
	CHECK64((int64_t) call64(UNIX64_SYS_FUTEX_WAIT, word, 7, timeout, 0, 0) == -110);
	CHECK64((int64_t) call64(UNIX64_SYS_FUTEX_WAIT, word, 7, UINT64_MAX, 0, 0) == -14);
	time.nanoseconds = 1000000000;
	memcpy(user_buffer + 16, &time, sizeof(time));
	CHECK64((int64_t) call64(UNIX64_SYS_FUTEX_WAIT, word, 7, timeout, 0, 0) == -22);
	time.seconds = INT64_MAX; time.nanoseconds = 0;
	memcpy(user_buffer + 16, &time, sizeof(time));
	CHECK64((int64_t) call64(UNIX64_SYS_FUTEX_WAIT, word, 7, timeout, 0, 0) == -22);
	time.seconds = -1;
	memcpy(user_buffer + 16, &time, sizeof(time));
	CHECK64((int64_t) call64(UNIX64_SYS_FUTEX_WAIT, word, 7, timeout, 0, 0) == -22);
	time.seconds = 0; time.nanoseconds = 1;
	memcpy(user_buffer + 16, &time, sizeof(time));
	for (int mode = 1; mode <= 6; mode++) {
		static const int expected[] = {0, 0, -110, -12, -4, -22, 0};

		wait_mode64 = mode; wake_calls64 = close_wait64 = wake_error64 = 0;
		wait_start64 = UINT64_MAX;
		unix_wait_tick64(wait_start64);
		CHECK64((int64_t) call64(UNIX64_SYS_FUTEX_WAIT, word, 7, timeout, 0, 0) ==
			expected[mode]);
		CHECK64(pins64 == 0 && !irq_off64);
		CHECK64(call64(UNIX64_SYS_FUTEX_WAKE, word, 0, 0, 0, 0) == 0);
	}
	close_wait64 = 0;
	CHECK64((int64_t) call64(UNIX64_SYS_FUTEX_WAKE, UINT64_MAX, 0, 0, 0, 0) == -22);
	CHECK64((int64_t) call64(UNIX64_SYS_FUTEX_WAKE, 0, 0, 0, 0, 0) == -14);
	unix_wait_tick64(1234);
	CHECK64(call64(UNIX64_SYS_CLOCK_GET, timeout, 0, 0, 0, 0) == 0);
	memcpy(&time, user_buffer + 16, sizeof(time));
	CHECK64(time.seconds == 12 && time.nanoseconds == 340000000);
	CHECK64((int64_t) call64(UNIX64_SYS_CLOCK_GET, UINT64_MAX, 0, 0, 0, 0) == -14);
	unix_clock_start64(1000);
	CHECK64(call64(UNIX64_SYS_CLOCK_GET, timeout, UNIX64_CLOCK_REALTIME, 0, 0, 0) == 0);
	memcpy(&time, user_buffer + 16, sizeof(time));
	CHECK64(time.seconds == 1012 && time.nanoseconds == 340000000);
	CHECK64((int64_t) call64(UNIX64_SYS_CLOCK_GET, timeout, 2, 0, 0, 0) == -22);
	return 0;
}

static int test_unix_fcntl64(void)
{
	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	memcpy(user_buffer, "app.txt", 8);
	CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer, 0, 0, 0, 0) == 3);
	CHECK64(process_file_dup264(&process, 3, 4) == 0);
	struct UNIX_FILE64 *shared = process.files[3].shared;

	shared->handle.pos = 17;
	for (uint64_t fd = 0; fd <= 3; fd++) {
		CHECK64(call64(UNIX64_SYS_FCNTL, fd, UNIX64_F_GETFD, UINT64_MAX, 0, 0) == 0);
		CHECK64(call64(UNIX64_SYS_FCNTL, fd, UNIX64_F_SETFD, UNIX64_FD_CLOEXEC, 0, 0) == 0);
		CHECK64(call64(UNIX64_SYS_FCNTL, fd, UNIX64_F_GETFD, 0, 0, 0) == UNIX64_FD_CLOEXEC);
		CHECK64((int64_t) call64(UNIX64_SYS_FCNTL, fd, UNIX64_F_SETFD, 2, 0, 0) == -22);
		CHECK64((int64_t) call64(UNIX64_SYS_FCNTL, fd, UNIX64_F_SETFD,
			(1ULL << 32) | UNIX64_FD_CLOEXEC, 0, 0) == -22);
		CHECK64((int64_t) call64(UNIX64_SYS_FCNTL, fd,
			(1ULL << 32) | UNIX64_F_SETFD, 0, 0, 0) == -22);
		CHECK64((int64_t) call64(UNIX64_SYS_FCNTL, fd, UINT64_MAX, 0, 0, 0) == -22);
		CHECK64(call64(UNIX64_SYS_FCNTL, fd, UNIX64_F_GETFD, 0, 0, 0) == UNIX64_FD_CLOEXEC);
		CHECK64(call64(UNIX64_SYS_FCNTL, fd, UNIX64_F_SETFD, 0, 0, 0) == 0);
		CHECK64(call64(UNIX64_SYS_FCNTL, fd, UNIX64_F_GETFD, 0, 0, 0) == 0);
	}
	CHECK64(call64(UNIX64_SYS_FCNTL, 3, UNIX64_F_SETFD, UNIX64_FD_CLOEXEC, 0, 0) == 0);
	CHECK64(call64(UNIX64_SYS_FCNTL, 4, UNIX64_F_GETFD, 0, 0, 0) == 0);
	CHECK64(shared->references == 2 && shared->handle.pos == 17);
	/* Status is per OFD: access mode comes from open, APPEND/NONBLOCK alias. */
	CHECK64(call64(UNIX64_SYS_FCNTL, 0, UNIX64_F_GETFL, UINT64_MAX, 0, 0) ==
		UNIX64_FL_RDONLY);
	CHECK64(call64(UNIX64_SYS_FCNTL, 2, UNIX64_F_GETFL, 0, 0, 0) == UNIX64_FL_WRONLY);
	CHECK64(call64(UNIX64_SYS_FCNTL, 3, UNIX64_F_GETFL, 0, 0, 0) == UNIX64_FL_RDONLY);
	CHECK64(call64(UNIX64_SYS_FCNTL, 3, UNIX64_F_SETFL,
		UNIX64_FL_RDWR | UNIX64_FL_APPEND | UNIX64_FL_NONBLOCK, 0, 0) == 0);
	CHECK64(call64(UNIX64_SYS_FCNTL, 4, UNIX64_F_GETFL, 0, 0, 0) ==
		(UNIX64_FL_RDONLY | UNIX64_FL_APPEND | UNIX64_FL_NONBLOCK));
	CHECK64((int64_t) call64(UNIX64_SYS_WRITE, 4, (uintptr_t) user_buffer, 1, 0, 0) == -9);
	CHECK64((int64_t) call64(UNIX64_SYS_FCNTL, 3, UNIX64_F_SETFL, 16, 0, 0) == -22);
	CHECK64((int64_t) call64(UNIX64_SYS_FCNTL, 3, UNIX64_F_SETFL,
		(1ULL << 32) | UNIX64_FL_APPEND, 0, 0) == -22);
	CHECK64(call64(UNIX64_SYS_FCNTL, 4, UNIX64_F_SETFL, UNIX64_FL_APPEND, 0, 0) == 0);
	CHECK64(call64(UNIX64_SYS_FCNTL, 3, UNIX64_F_GETFL, 0, 0, 0) == UNIX64_FL_APPEND);
	CHECK64(call64(UNIX64_SYS_FCNTL, 1, UNIX64_F_SETFL, UNIX64_FL_APPEND, 0, 0) == 0);
	CHECK64(call64(UNIX64_SYS_FCNTL, 2, UNIX64_F_GETFL, 0, 0, 0) ==
		(UNIX64_FL_WRONLY | UNIX64_FL_APPEND));
	CHECK64(call64(UNIX64_SYS_FCNTL, 0, UNIX64_F_GETFL, 0, 0, 0) == UNIX64_FL_RDONLY);
	int fd;

	CHECK64(process_file_open_legacy64(&process, "app.txt", 0, &fd) == 0 && fd == 5);
	CHECK64(process_file_open64(&process, "app.txt", FILE_WRITING64,
		PROCESS_FILE_READ64 | PROCESS_FILE_WRITE64, 0, &fd) == 0);
	CHECK64(fd == 6 && call64(UNIX64_SYS_FCNTL, 5, UNIX64_F_GETFL, 0, 0, 0) ==
		UNIX64_FL_RDWR);
	CHECK64(call64(UNIX64_SYS_FCNTL, 6, UNIX64_F_GETFL, 0, 0, 0) == UNIX64_FL_RDWR);
	/* An inherited legacy read/write FAT FD uses the same checked UNIX write. */
	CHECK64(call64(UNIX64_SYS_WRITE, 5, (uintptr_t) user_buffer, 1, 0, 0) == 1);
	CHECK64(call64(UNIX64_SYS_CLOSE, 5, 0, 0, 0, 0) == 0);
	CHECK64(call64(UNIX64_SYS_CLOSE, 6, 0, 0, 0, 0) == 0);
	CHECK64((int64_t) call64(UNIX64_SYS_CLOSE, (1ULL << 32) | 4, 0, 0, 0, 0) == -9);
	CHECK64((int64_t) call64(UNIX64_SYS_CLOSE, UINT64_MAX, 0, 0, 0, 0) == -9);
	CHECK64(shared->references == 2 && process.files[4].used);
	CHECK64(call64(UNIX64_SYS_FCNTL, 1, UNIX64_F_SETFD, UNIX64_FD_CLOEXEC, 0, 0) == 0);
	CHECK64(call64(UNIX64_SYS_CLOSE, 1, 0, 0, 0, 0) == 0);
	CHECK64(!process.files[1].used && !process.files[1].cloexec);
	CHECK64((int64_t) call64(UNIX64_SYS_CLOSE, 1, 0, 0, 0, 0) == -9);
	CHECK64(call64(UNIX64_SYS_CLOSE, 3, 0, 0, 0, 0) == 0);
	CHECK64(!process.files[3].cloexec && process.files[3].shared == NULL);
	CHECK64((int64_t) call64(UNIX64_SYS_CLOSE, 3, 0, 0, 0, 0) == -9);
	const uint64_t invalid[] = {1, 3, 7, PROCESS64_MAX_FILES, UINT64_MAX, (1ULL << 32) | 4};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		CHECK64((int64_t) call64(UNIX64_SYS_FCNTL, invalid[i], UNIX64_F_GETFD, 0, 0, 0) == -9);
		CHECK64((int64_t) call64(UNIX64_SYS_FCNTL, invalid[i], UNIX64_F_SETFD, 0, 0, 0) == -9);
		CHECK64((int64_t) call64(UNIX64_SYS_FCNTL, invalid[i], UNIX64_F_GETFL, 0, 0, 0) == -9);
		CHECK64((int64_t) call64(UNIX64_SYS_FCNTL, invalid[i], UNIX64_F_SETFL, 0, 0, 0) == -9);
	}
	CHECK64(shared->references == 1 && shared->handle.pos == 17);
	CHECK64(call64(UNIX64_SYS_FCNTL, 4, UNIX64_F_GETFD, 0, 0, 0) == 0);
	CHECK64(!irq_off64 && abi_error == 0);
	return 0;
}

static int test_unix_dupfd64(void)
{
	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	memcpy(user_buffer, "app.txt", 8);
	CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer,
		UNIX64_OPEN_CLOEXEC, 0, 0, 0) == 3);
	struct UNIX_FILE64 *shared = process.files[3].shared;

	shared->handle.pos = 17;
	const uint64_t commands[] = {UNIX64_F_DUPFD, UNIX64_F_DUPFD_CLOEXEC};

	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		CHECK64((int64_t) call64(UNIX64_SYS_FCNTL, 7, commands[i], 3, 0, 0) == -9);
		CHECK64((int64_t) call64(UNIX64_SYS_FCNTL, (1ULL << 32) | 3,
			commands[i], 3, 0, 0) == -9);
		const uint64_t minimums[] = {PROCESS64_MAX_FILES, UINT64_MAX, (1ULL << 32) | 3};

		for (size_t j = 0; j < sizeof(minimums) / sizeof(minimums[0]); j++) {
			CHECK64((int64_t) call64(UNIX64_SYS_FCNTL, 3, commands[i], minimums[j], 0, 0)
				== -22);
		}
	}
	CHECK64(shared->references == 1 && !process.files[4].used);
	CHECK64(call64(UNIX64_SYS_FCNTL, 3, UNIX64_F_DUPFD, 5, 0, 0) == 5);
	CHECK64(call64(UNIX64_SYS_FCNTL, 3, UNIX64_F_DUPFD_CLOEXEC, 3, 0, 0) == 4);
	CHECK64(process.files[5].shared == shared && process.files[4].shared == shared);
	CHECK64(call64(UNIX64_SYS_FCNTL, 5, UNIX64_F_GETFD, 0, 0, 0) == 0);
	CHECK64(call64(UNIX64_SYS_FCNTL, 4, UNIX64_F_GETFD, 0, 0, 0) == UNIX64_FD_CLOEXEC);
	CHECK64(call64(UNIX64_SYS_FCNTL, 5, UNIX64_F_DUPFD, 3, 0, 0) == 6);
	CHECK64(call64(UNIX64_SYS_FCNTL, 5, UNIX64_F_DUPFD_CLOEXEC, 7, 0, 0) == 7);
	for (int fd = 8; fd < PROCESS64_MAX_FILES; fd++) {
		CHECK64(call64(UNIX64_SYS_FCNTL, 3, UNIX64_F_DUPFD, 3, 0, 0) == (uint64_t) fd);
	}
	CHECK64((int64_t) call64(UNIX64_SYS_FCNTL, 3, UNIX64_F_DUPFD, 3, 0, 0) == -24);
	for (uint64_t fd = 8; fd < PROCESS64_MAX_FILES; fd++) {
		CHECK64(call64(UNIX64_SYS_CLOSE, fd, 0, 0, 0, 0) == 0);
	}
	CHECK64(shared->references == 5 && shared->handle.pos == 17);
	process_files_close64(&process, 1);
	CHECK64(!process.files[3].used && !process.files[4].used && !process.files[7].used);
	CHECK64(process.files[5].used && process.files[6].used && shared->references == 2);
	CHECK64(call64(UNIX64_SYS_FCNTL, 5, UNIX64_F_DUPFD, 3, 0, 0) == 3);
	CHECK64(process.files[3].shared == shared && shared->handle.pos == 17);
	/* Stdio is an ordinary slot: a closed stdin is the lowest free FD. */
	struct UNIX_FILE64 *output = process.files[1].shared;

	CHECK64(call64(UNIX64_SYS_CLOSE, 0, 0, 0, 0, 0) == 0);
	CHECK64(call64(UNIX64_SYS_FCNTL, 5, UNIX64_F_DUPFD, 0, 0, 0) == 0);
	CHECK64(process.files[0].shared == shared && shared->references == 4);
	CHECK64(call64(UNIX64_SYS_FCNTL, 1, UNIX64_F_DUPFD_CLOEXEC, 0, 0, 0) == 4);
	CHECK64(process.files[4].shared == output && output->references == 3);
	CHECK64(process.files[4].cloexec && call64(UNIX64_SYS_ISATTY, 4, 0, 0, 0, 0) == 0);
	CHECK64((int64_t) call64(UNIX64_SYS_ISATTY, 0, 0, 0, 0, 0) == -25);
	CHECK64(!irq_off64 && abi_error == 0);
	return 0;
}

static int test_unix_dup264(void)
{
	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	memcpy(user_buffer, "app.txt", 8);
	for (int fd = 3; fd <= 4; fd++) {
		CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer,
			UNIX64_OPEN_CLOEXEC, 0, 0, 0) == (uint64_t) fd);
	}
	struct UNIX_FILE64 *source = process.files[3].shared;
	struct UNIX_FILE64 *target = process.files[4].shared;
	const uint64_t invalid[] = {PROCESS64_MAX_FILES, UINT64_MAX, (1ULL << 32) | 3};

	source->handle.pos = 17;
	target->handle.pos = 29;
	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		CHECK64((int64_t) call64(UNIX64_SYS_DUP2, invalid[i], 4, 0, 0, 0) == -9);
		CHECK64((int64_t) call64(UNIX64_SYS_DUP2, 3, invalid[i], 0, 0, 0) == -9);
	}
	CHECK64((int64_t) call64(UNIX64_SYS_DUP2, 7, 4, 0, 0, 0) == -9);
	CHECK64(process.files[4].shared == target && target->references == 1);
	CHECK64(process.files[4].cloexec && target->handle.pos == 29);
	CHECK64(call64(UNIX64_SYS_DUP2, 3, 3, 0, 0, 0) == 3);
	CHECK64(process.files[3].cloexec && source->references == 1);
	CHECK64(call64(UNIX64_SYS_DUP2, 3, 4, 0, 0, 0) == 4);
	CHECK64(process.files[4].shared == source && !process.files[4].cloexec);
	CHECK64(target->references == 0 && source->references == 2);
	CHECK64(call64(UNIX64_SYS_DUP2, 3, 7, 0, 0, 0) == 7);
	CHECK64(call64(UNIX64_SYS_DUP2, 3, 4, 0, 0, 0) == 4);
	CHECK64(source->references == 3 && source->handle.pos == 17);
	CHECK64(call64(UNIX64_SYS_CLOSE, 3, 0, 0, 0, 0) == 0);
	CHECK64((int64_t) call64(UNIX64_SYS_DUP2, 3, 3, 0, 0, 0) == -9);
	CHECK64(source->references == 2 && process.files[7].shared == source);
	/* Save stdout, redirect it to a file, then restore the console alias. */
	struct UNIX_FILE64 *output = process.files[1].shared;
	uintptr_t buffer = (uintptr_t) user_buffer;
	uint32_t writes = console_writes;

	CHECK64(call64(UNIX64_SYS_FCNTL, 1, UNIX64_F_DUPFD, 0, 0, 0) == 3);
	CHECK64(call64(UNIX64_SYS_DUP2, 4, 1, 0, 0, 0) == 1);
	CHECK64(process.files[1].shared == source && output->references == 2);
	CHECK64(source->references == 3 && !process.files[1].cloexec);
	CHECK64((int64_t) call64(UNIX64_SYS_ISATTY, 1, 0, 0, 0, 0) == -25);
	CHECK64((int64_t) call64(UNIX64_SYS_WRITE, 1, buffer, 1, 0, 0) == -9);
	CHECK64(call64(UNIX64_SYS_DUP2, 3, 1, 0, 0, 0) == 1 && source->references == 2);
	CHECK64(call64(UNIX64_SYS_WRITE, 1, buffer, 1, 0, 0) == 1);
	CHECK64(call64(UNIX64_SYS_CLOSE, 3, 0, 0, 0, 0) == 0 && output->references == 2);
	CHECK64(console_writes == writes + 1);
	/* Console input stays read-only and output write-only through any alias. */
	CHECK64(call64(UNIX64_SYS_DUP2, 0, 5, 0, 0, 0) == 5);
	CHECK64((int64_t) call64(UNIX64_SYS_WRITE, 5, buffer, 0, 0, 0) == -9);
	CHECK64((int64_t) call64(UNIX64_SYS_READ, 2, buffer, 1, 0, 0) == -9);
	CHECK64(console_writes == writes + 1);
	CHECK64(!irq_off64 && abi_error == 0);
	return 0;
}

static int test_unix_seek64(void)
{
	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer, 0, 0, 0, 0) == 3);
	CHECK64(call64(UNIX64_SYS_DUP2, 3, 4, 0, 0, 0) == 4);
	struct FDHANDLE64 *handle = &process.files[3].shared->handle;

	handle->info.size = 100;
	handle->cluster = 7;
	seek_mutate64 = 1;
	CHECK64(call64(UNIX64_SYS_SEEK, 3, 20, 0, 0, 0) == 20);
	CHECK64(call64(UNIX64_SYS_SEEK, 4, 5, 1, 0, 0) == 25);
	CHECK64(call64(UNIX64_SYS_SEEK, 3, (uint64_t) -10, 2, 0, 0) == 90);
	CHECK64(handle->pos == 90 && handle->cluster == 10);
	struct FDHANDLE64 saved = *handle;
	uint32_t calls = seek_calls;

	CHECK64((int64_t) call64(UNIX64_SYS_SEEK, 3, INT64_MIN, 1, 0, 0) == -22);
	CHECK64((int64_t) call64(UNIX64_SYS_SEEK, 3, INT64_MAX, 1, 0, 0) == -95);
	CHECK64((int64_t) call64(UNIX64_SYS_SEEK, 3, 11, 1, 0, 0) == -95);
	CHECK64((int64_t) call64(UNIX64_SYS_SEEK, 3, 0, (1ULL << 32) | 1, 0, 0) == -22);
	CHECK64((int64_t) call64(UNIX64_SYS_SEEK, 0, 0, 0, 0, 0) == -29);
	CHECK64((int64_t) call64(UNIX64_SYS_SEEK, 7, 0, 0, 0, 0) == -9);
	mutex_error64 = -4;
	CHECK64((int64_t) call64(UNIX64_SYS_SEEK, 3, 0, 0, 0, 0) == -4);
	mutex_error64 = 0;
	CHECK64(seek_calls == calls && memcmp(handle, &saved, sizeof(saved)) == 0);
	seek_result = -1;
	CHECK64((int64_t) call64(UNIX64_SYS_SEEK, 4, 50, 0, 0, 0) == -5);
	CHECK64(seek_calls == calls + 1 && memcmp(handle, &saved, sizeof(saved)) == 0);
	CHECK64(held_mutex64 == NULL);
	seek_result = 0;
	CHECK64(call64(UNIX64_SYS_SEEK, 4, 0, 2, 0, 0) == 100);
	CHECK64(call64(UNIX64_SYS_SEEK, 3, (uint64_t) -100, 1, 0, 0) == 0);
	CHECK64(held_mutex64 == NULL && !irq_off64 && abi_error == 0);
	return 0;
}

static int64_t backend_read64(struct UNIX_FILE64 *file, void *buffer, size_t size)
{
	assert(held_mutex64 == &file->mutex && size == 8);
	memcpy(buffer, "ok", 2);
	return 2;
}

static int64_t stream_read64(struct UNIX_FILE64 *file, void *buffer, size_t size)
{
	(void) file; (void) buffer; (void) size;
	assert(held_mutex64 == NULL);
	return 1;
}

static int backend_writes64, backend_appends64;
static int64_t backend_append64;
static int64_t backend_write64(struct UNIX_FILE64 *file, const void *buffer,
	size_t size)
{
	assert(held_mutex64 == &file->mutex && size == 8);
	backend_writes64++;
	return memcmp(buffer, "ok", 2) == 0 ? 3 : -5;
}

static int64_t backend_seek64(struct UNIX_FILE64 *file, int64_t offset, int whence)
{
	assert(held_mutex64 == &file->mutex);
	if (offset == 0 && whence == 2) {
		backend_appends64++;
		return backend_append64;
	}
	assert(offset == 7 && whence == 1);
	return -29;
}

static int backend_stat_error64;
static int backend_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info)
{
	assert(held_mutex64 == &file->mutex);
	info->size64 = 42;
	info->identity64 = 1234;
	return backend_stat_error64;
}

static int test_file_ops64(void)
{
	static const struct PROCESS_FILE_OPS64 ops = {
		.read = backend_read64, .write = backend_write64, .seek = backend_seek64,
		.stat = backend_stat64,
	};
	static const struct PROCESS_FILE_OPS64 missing_ops = {0};
	static const struct PROCESS_FILE_OPS64 stream_ops = {.read = stream_read64};
	const unsigned int rw = PROCESS_FILE_READ64 | PROCESS_FILE_WRITE64;
	struct UNIX_FILE64 stream = {
		.references = 1, .flags = PROCESS_FILE_READ64, .ops = &stream_ops,
	};
	struct PROCESS64_FILE stream_file = {.used = 1, .shared = &stream};
	struct UNIX_FILE64 shared = {.references = 1, .flags = rw, .ops = &ops};
	struct UNIX_FILE64 unsupported = {.references = 1, .flags = rw, .ops = &missing_ops};
	struct PROCESS64_FILE file = {.used = 1, .shared = &shared};
	struct PROCESS64_FILE missing = {.used = 1, .shared = &unsupported};
	char buffer[8] = {0};
	int reads = checked_calls64;
	uint32_t seeks = seek_calls;

	CHECK64(process_file_read64(&file, buffer, sizeof(buffer)) == 2);
	CHECK64(buffer[0] == 'o' && buffer[1] == 'k' && buffer[2] == 0);
	CHECK64(process_file_write64(&file, buffer, sizeof(buffer)) == 3);
	CHECK64(process_file_seek64(&file, 7, 1) == -29);
	/* Missing directions are EBADF; a stream has no cursor or mutex. */
	CHECK64(process_file_read64(&missing, buffer, sizeof(buffer)) == -9);
	CHECK64(process_file_write64(&missing, buffer, sizeof(buffer)) == -9);
	CHECK64(process_file_write64(NULL, buffer, sizeof(buffer)) == -9);
	CHECK64(process_file_write64(&file, NULL, sizeof(buffer)) == -22);
	CHECK64(process_file_write64(&file, buffer, SIZE_MAX) == -22);
	CHECK64(process_file_seek64(&missing, 7, 1) == -29);
	CHECK64(process_file_read64(&stream_file, buffer, sizeof(buffer)) == 1);
	/* Access mode gates direction before any backend call. */
	int writes = backend_writes64;

	shared.flags = PROCESS_FILE_READ64;
	CHECK64(process_file_check64(&file, 1) == -9 && process_file_check64(&file, 0) == 0);
	CHECK64(process_file_write64(&file, buffer, sizeof(buffer)) == -9);
	shared.flags = PROCESS_FILE_WRITE64;
	CHECK64(process_file_check64(&file, 0) == -9);
	CHECK64(process_file_read64(&file, buffer, sizeof(buffer)) == -9);
	CHECK64(backend_writes64 == writes && backend_appends64 == 0);
	/* APPEND moves to EOF under the same mutex; a failed move writes nothing. */
	shared.flags = rw | PROCESS_FILE_APPEND64;
	CHECK64(process_file_write64(&file, buffer, sizeof(buffer)) == 3);
	CHECK64(backend_appends64 == 1 && backend_writes64 == writes + 1);
	backend_append64 = -5;
	CHECK64(process_file_write64(&file, buffer, sizeof(buffer)) == -5);
	CHECK64(backend_appends64 == 2 && backend_writes64 == writes + 1);
	backend_append64 = 0;
	shared.flags = rw;
	struct FILE_INFO64 info;

	memset(&info, 0xa5, sizeof(info));
	CHECK64(process_file_stat64(&file, &info) == 0);
	CHECK64(info.size64 == 42 && info.identity64 == 1234 && info.reserved64 == 0);
	struct FILE_INFO64 saved = info;

	backend_stat_error64 = -5;
	CHECK64(process_file_stat64(&file, &info) == -5);
	CHECK64(memcmp(&info, &saved, sizeof(info)) == 0);
	backend_stat_error64 = 0;
	CHECK64(process_file_stat64(&missing, &info) == -95);
	CHECK64(process_file_stat64(NULL, &info) == -9);
	CHECK64(process_file_stat64(&file, NULL) == -22);
	CHECK64(memcmp(&info, &saved, sizeof(info)) == 0);
	CHECK64(held_mutex64 == NULL && checked_calls64 == reads && seek_calls == seeks);
	return 0;
}

static int test_unix_open_write64(void)
{
	const uint64_t invalid[] = {
		UNIX64_OPEN_WRONLY | UNIX64_OPEN_RDWR, UNIX64_OPEN_CREAT, UNIX64_OPEN_TRUNC,
		UNIX64_OPEN_RDWR | 128, UNIX64_OPEN_WRONLY | (1ULL << 32),
		UNIX64_OPEN_WRONLY | UNIX64_OPEN_EXCL,
	};
	uintptr_t path = (uintptr_t) user_buffer;
	uintptr_t data = (uintptr_t) user_buffer + 16;

	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		CHECK64((int64_t) call64(UNIX64_SYS_OPEN, path, invalid[i], 0, 0, 0) == -22);
	}
	CHECK64(checked_calls64 == 0 && !process.files[3].used);
	/* Write access selects the checked backend's writing mode and OFD access. */
	CHECK64(call64(UNIX64_SYS_OPEN, path, UNIX64_OPEN_WRONLY | UNIX64_OPEN_CREAT |
		UNIX64_OPEN_TRUNC | UNIX64_OPEN_APPEND, 0, 0, 0) == 3);
	CHECK64(opened_flags64 == (FILE_WRITING64 | FILE_CREATE64 | FILE_TRUNCATE64));
	CHECK64(call64(UNIX64_SYS_FCNTL, 3, UNIX64_F_GETFL, 0, 0, 0) ==
		(UNIX64_FL_WRONLY | UNIX64_FL_APPEND));
	CHECK64((int64_t) call64(UNIX64_SYS_READ, 3, data, 8, 0, 0) == -9);
	/* APPEND seeks to EOF before the checked write under the OFD mutex. */
	CHECK64(call64(UNIX64_SYS_WRITE, 3, data, 8, 0, 0) == 3);
	CHECK64(seek_calls == 1 && last_offset == 0 && last_whence == 2 && write_calls == 1);
	CHECK64(call64(UNIX64_SYS_OPEN, path, UNIX64_OPEN_RDWR, 0, 0, 0) == 4);
	CHECK64(opened_flags64 == FILE_WRITING64);
	CHECK64(call64(UNIX64_SYS_FCNTL, 4, UNIX64_F_GETFL, 0, 0, 0) == UNIX64_FL_RDWR);
	CHECK64(call64(UNIX64_SYS_READ, 4, data, 8, 0, 0) == 7);
	CHECK64(call64(UNIX64_SYS_OPEN, path, UNIX64_OPEN_APPEND, 0, 0, 0) == 5);
	CHECK64(opened_flags64 == 0 && call64(UNIX64_SYS_FCNTL, 5, UNIX64_F_GETFL, 0, 0, 0) ==
		(UNIX64_FL_RDONLY | UNIX64_FL_APPEND));
	/* EXCL reaches the backend, and its EEXIST publishes no descriptor. */
	checked_error64 = -17;
	CHECK64((int64_t) call64(UNIX64_SYS_OPEN, path, UNIX64_OPEN_WRONLY |
		UNIX64_OPEN_CREAT | UNIX64_OPEN_EXCL, 0, 0, 0) == -17);
	CHECK64(opened_flags64 == (FILE_WRITING64 | FILE_CREATE64 | FD64_OPEN_EXCL));
	CHECK64(!process.files[6].used);
	checked_error64 = 0;
	/* Checked FAT errors reach UNIX callers unchanged. */
	const int64_t errors[] = {-5, -27, -28, -30};

	for (size_t i = 0; i < sizeof(errors) / sizeof(errors[0]); i++) {
		io_result = errors[i];
		CHECK64((int64_t) call64(UNIX64_SYS_WRITE, 4, data, 8, 0, 0) == errors[i]);
	}
	CHECK64(write_calls == 5 && seek_calls == 1 && held_mutex64 == NULL);
	CHECK64(!irq_off64 && abi_error == 0 && pins64 == 0);
	return 0;
}

static int test_unix_ftruncate64(void)
{
	reset64();
	truncate_checked_calls64 = 0;
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer, 0, 0, 0, 0) == 3);
	CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer, UNIX64_OPEN_WRONLY, 0, 0, 0) == 4);
	/* Closed/out-of-range FDs, read-only OFDs and console streams fail early. */
	CHECK64((int64_t) call64(UNIX64_SYS_FTRUNCATE, 5, 0, 0, 0, 0) == -9);
	CHECK64((int64_t) call64(UNIX64_SYS_FTRUNCATE, 1ULL << 32 | 4, 0, 0, 0, 0) == -9);
	CHECK64((int64_t) call64(UNIX64_SYS_FTRUNCATE, 3, 0, 0, 0, 0) == -9);
	CHECK64((int64_t) call64(UNIX64_SYS_FTRUNCATE, 0, 0, 0, 0, 0) == -9);
	CHECK64((int64_t) call64(UNIX64_SYS_FTRUNCATE, 1, 0, 0, 0, 0) == -22);
	CHECK64(truncate_checked_calls64 == 0);
	/* The full signed length reaches the backend under the OFD mutex. */
	CHECK64(call64(UNIX64_SYS_FTRUNCATE, 4, 1ULL << 33, 0, 0, 0) == 0);
	CHECK64(truncate_checked_calls64 == 1 && truncate_size64 == 1LL << 33);
	checked_error64 = -22;
	CHECK64((int64_t) call64(UNIX64_SYS_FTRUNCATE, 4, (uint64_t) -1, 0, 0, 0) == -22);
	CHECK64(truncate_size64 == -1);
	const int64_t errors[] = {-5, -27, -28, -30};

	for (size_t i = 0; i < sizeof(errors) / sizeof(errors[0]); i++) {
		checked_error64 = (int) errors[i];
		CHECK64((int64_t) call64(UNIX64_SYS_FTRUNCATE, 4, 7, 0, 0, 0) == errors[i]);
	}
	checked_error64 = 0;
	mutex_error64 = -4;
	CHECK64((int64_t) call64(UNIX64_SYS_FTRUNCATE, 4, 7, 0, 0, 0) == -4);
	mutex_error64 = 0;
	CHECK64(truncate_checked_calls64 == 6 && held_mutex64 == NULL);
	CHECK64(!irq_off64 && abi_error == 0 && pins64 == 0);
	return 0;
}

static int test_unix_truncate64(void)
{
	reset64();
	truncate_checked_calls64 = truncate_error64 = 0;
	truncate_by_path64 = 1;
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	/* Path, empty-name and length errors precede any backend work. */
	CHECK64((int64_t) call64(UNIX64_SYS_TRUNCATE, 0, 0, 0, 0, 0) == -14);
	CHECK64((int64_t) call64(UNIX64_SYS_TRUNCATE, (uintptr_t) user_buffer,
		(uint64_t) -1, 0, 0, 0) == -22);
	CHECK64(checked_calls64 == 0 && truncate_checked_calls64 == 0);
	/* A writable lookup, then the full signed length, without an FD slot. */
	CHECK64(call64(UNIX64_SYS_TRUNCATE, (uintptr_t) user_buffer, 1ULL << 33, 0, 0, 0) == 0);
	CHECK64(strcmp(opened_name, "app.txt") == 0 && opened_flags64 == FILE_WRITING64);
	CHECK64(truncate_checked_calls64 == 1 && truncate_size64 == 1LL << 33);
	CHECK64(!process.files[3].used);
	/* Lookup errors (EISDIR, EACCES, ENOENT) skip the resize. */
	const int64_t lookup[] = {-21, -13, -2};

	for (size_t i = 0; i < sizeof(lookup) / sizeof(lookup[0]); i++) {
		checked_error64 = (int) lookup[i];
		CHECK64((int64_t) call64(UNIX64_SYS_TRUNCATE, (uintptr_t) user_buffer,
			0, 0, 0, 0) == lookup[i]);
	}
	checked_error64 = 0;
	CHECK64(truncate_checked_calls64 == 1);
	truncate_error64 = -27;
	CHECK64((int64_t) call64(UNIX64_SYS_TRUNCATE, (uintptr_t) user_buffer,
		7, 0, 0, 0) == -27);
	truncate_error64 = truncate_by_path64 = 0;
	user_buffer[0] = 0;
	CHECK64((int64_t) call64(UNIX64_SYS_TRUNCATE, (uintptr_t) user_buffer, 0, 0, 0, 0) == -2);
	CHECK64(truncate_checked_calls64 == 2 && held_mutex64 == NULL);
	CHECK64(!irq_off64 && abi_error == 0 && pins64 == 0);
	return 0;
}

static int test_unix_fsync64(void)
{
	reset64();
	fsync_calls64 = sync_volume_calls64 = 0;
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer, 0, 0, 0, 0) == 3);
	CHECK64((int64_t) call64(UNIX64_SYS_FSYNC, 4, 0, 0, 0, 0) == -9);
	CHECK64((int64_t) call64(UNIX64_SYS_FSYNC, 1ULL << 32 | 3, 0, 0, 0, 0) == -9);
	/* Console streams cannot synchronize; read-only FAT OFDs can. */
	CHECK64((int64_t) call64(UNIX64_SYS_FSYNC, 0, 0, 0, 0, 0) == -22);
	CHECK64((int64_t) call64(UNIX64_SYS_FSYNC, 2, 0, 0, 0, 0) == -22);
	CHECK64(fsync_calls64 == 0);
	CHECK64(call64(UNIX64_SYS_FSYNC, 3, 0, 0, 0, 0) == 0 && fsync_calls64 == 1);
	checked_error64 = -5;
	CHECK64((int64_t) call64(UNIX64_SYS_FSYNC, 3, 0, 0, 0, 0) == -5);
	CHECK64((int64_t) call64(UNIX64_SYS_SYNC, 0, 0, 0, 0, 0) == -5);
	checked_error64 = 0;
	CHECK64(call64(UNIX64_SYS_SYNC, 0, 0, 0, 0, 0) == 0 && sync_volume_calls64 == 2);
	mutex_error64 = -4;
	CHECK64((int64_t) call64(UNIX64_SYS_FSYNC, 3, 0, 0, 0, 0) == -4);
	mutex_error64 = 0;
	CHECK64(fsync_calls64 == 2 && held_mutex64 == NULL);
	CHECK64(!irq_off64 && abi_error == 0 && pins64 == 0);
	return 0;
}

static int test_unix_pio64(void)
{
	uintptr_t data = (uintptr_t) user_buffer + 16;

	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer, UNIX64_OPEN_RDWR, 0, 0, 0) == 3);
	struct FDHANDLE64 *handle = &process.files[3].shared->handle;

	handle->info.size = 100;
	handle->pos = 10;
	seek_mutate64 = 1;
	/* A handle copy seeks and transfers; the shared cursor stays at 10. */
	CHECK64(call64(UNIX64_SYS_PREAD, 3, data, 8, 20, 0) == 7);
	CHECK64(seek_calls == 1 && last_offset == 20 && last_whence == 0);
	CHECK64(io_handle64 != handle && handle->pos == 10);
	CHECK64(user_buffer[16] == 0x7c && user_buffer[22] == 0x7c);
	CHECK64(call64(UNIX64_SYS_PWRITE, 3, data, 8, 30, 0) == 3);
	CHECK64(write_calls == 1 && last_offset == 30 && io_handle64 != handle);
	CHECK64(handle->pos == 10 && handle->cluster == 0);
	/* Beyond EOF: reads see EOF, writes cannot create holes. */
	int reads = checked_calls64;

	CHECK64(call64(UNIX64_SYS_PREAD, 3, data, 8, 101, 0) == 0);
	CHECK64((int64_t) call64(UNIX64_SYS_PWRITE, 3, data, 8, 101, 0) == -95);
	CHECK64(checked_calls64 == reads && write_calls == 1);
	CHECK64((int64_t) call64(UNIX64_SYS_PREAD, 3, data, 8, (uint64_t) -1, 0) == -22);
	CHECK64((int64_t) call64(UNIX64_SYS_PWRITE, 3, data, 0, (uint64_t) -1, 0) == -22);
	CHECK64(call64(UNIX64_SYS_PREAD, 3, data, 0, 5, 0) == 0);
	CHECK64(seek_calls == 2);
	/* Descriptor and direction checks precede ESPIPE on console streams. */
	CHECK64((int64_t) call64(UNIX64_SYS_PREAD, 9, data, 8, 0, 0) == -9);
	CHECK64((int64_t) call64(UNIX64_SYS_PREAD, 1, data, 8, 0, 0) == -9);
	CHECK64((int64_t) call64(UNIX64_SYS_PREAD, 0, data, 8, 0, 0) == -29);
	CHECK64((int64_t) call64(UNIX64_SYS_PWRITE, 1, data, 8, 0, 0) == -29);
	CHECK64(console_reads == 0 && console_writes == 0);
	/* APPEND OFDs read positionally but reject pwrite before backend I/O. */
	CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer, UNIX64_OPEN_RDWR |
		UNIX64_OPEN_APPEND, 0, 0, 0) == 4);
	process.files[4].shared->handle.info.size = 100;
	CHECK64((int64_t) call64(UNIX64_SYS_PWRITE, 4, data, 8, 0, 0) == -95);
	CHECK64(call64(UNIX64_SYS_PREAD, 4, data, 8, 0, 0) == 7);
	CHECK64(write_calls == 1 && seek_calls == 3);
	/* Seek/read failures propagate and still leave the cursor alone. */
	seek_result = -1;
	CHECK64((int64_t) call64(UNIX64_SYS_PREAD, 3, data, 8, 5, 0) == -5);
	seek_result = 0;
	checked_error64 = -5;
	CHECK64((int64_t) call64(UNIX64_SYS_PREAD, 3, data, 8, 5, 0) == -5);
	checked_error64 = 0;
	CHECK64(handle->pos == 10 && held_mutex64 == NULL);
	CHECK64(!irq_off64 && abi_error == 0 && pins64 == 0);
	return 0;
}

static int stat_call64(uint64_t number, uint64_t target, struct UNIX_STAT64 *wire)
{
	uintptr_t output = (uintptr_t) user_buffer + 256;
	int64_t result;

	memset(user_buffer + 256, 0xa5, sizeof(*wire));
	result = (int64_t) call64(number, target, output, 0, 0, 0);
	memcpy(wire, user_buffer + 256, sizeof(*wire));
	return (int) result;
}

static int test_unix_stat64(void)
{
	static const struct {
		uint16_t date, time;
		int64_t seconds;
	} times[] = {
		{0x5c21, 0, 1767225600}, {0x285d, 0x6dbd, 951831958},
		{0x0021, 0, 315532800}, {0xff9f, 0xbf7d, 4354819198LL},
		{0, 0, 0}, {0x0001, 0, 0}, {0x01a1, 0, 0}, {0x0021, 24U << 11, 0},
	};
	struct UNIX_STAT64 wire;

	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer, 0, 0, 0, 0) == 3);
	CHECK64(stat_call64(UNIX64_SYS_FSTAT, 3, &wire) == 0);
	CHECK64(wire.device == 1 && wire.inode == 0x200000040UL && wire.links == 1);
	CHECK64(wire.size == 123 && wire.blocks == 1 && wire.block_size == 512);
	CHECK64(wire.mode == (UNIX64_S_IFREG | 0755) && wire.uid == 0 && wire.gid == 0);
	CHECK64(wire.special_device == 0 && wire.reserved[0] == 0 && wire.reserved[1] == 0);
	CHECK64(wire.modify_time.nanoseconds == 0 && wire.access_time.seconds == 0);
	/* FAT date/time is read as UTC; absent or invalid fields are 0. */
	for (size_t i = 0; i < sizeof(times) / sizeof(times[0]); i++) {
		stat_date64 = times[i].date;
		stat_time64 = times[i].time;
		CHECK64(stat_call64(UNIX64_SYS_FSTAT, 3, &wire) == 0);
		CHECK64(wire.modify_time.seconds == times[i].seconds);
		CHECK64(wire.access_time.seconds == times[i].seconds);
		CHECK64(wire.change_time.seconds == times[i].seconds);
	}
	stat_flags64 = FILE_READONLY64;
	CHECK64(stat_call64(UNIX64_SYS_FSTAT, 3, &wire) == 0 && wire.mode == (UNIX64_S_IFREG | 0555));
	stat_flags64 = FILE_DIRECTORY64 | FILE_VOLUME_READONLY64;
	stat_identity64 = 0;
	CHECK64(stat_call64(UNIX64_SYS_STAT, (uintptr_t) user_buffer, &wire) == 0);
	CHECK64(wire.mode == (UNIX64_S_IFDIR | 0755) && wire.inode == 1);
	CHECK64(strcmp(opened_name, "app.txt") == 0);
	stat_flags64 = FILE_DIRECTORY64 | FILE_READONLY64;
	CHECK64(stat_call64(UNIX64_SYS_STAT, (uintptr_t) user_buffer, &wire) == 0);
	CHECK64(wire.mode == (UNIX64_S_IFDIR | 0555));
	/* What the backend keeps wins; a read-only volume still takes write bits. */
	stat_attr64 = (struct VFS_ATTR64) {UNIX64_S_IFDIR | 02775, 501, 502, 3, 4, 5, 6};
	CHECK64(stat_call64(UNIX64_SYS_STAT, (uintptr_t) user_buffer, &wire) == 0);
	CHECK64(wire.mode == (UNIX64_S_IFDIR | 02555) && wire.uid == 501 && wire.gid == 502);
	CHECK64(wire.links == 3 && wire.access_time.seconds == 4);
	CHECK64(wire.modify_time.seconds == 5 && wire.change_time.seconds == 6);
	/* ACCESS: real IDs unless asked, EROFS first, defaults for FAT. */
	real_ids64 = 0;
	CHECK64((int64_t) call64(UNIX64_SYS_ACCESS, (uintptr_t) user_buffer, 5, 0, 0, 0) == -13);
	CHECK64(real_ids64 == 1 && attr_args64[0] == (UNIX64_S_IFDIR | 02775));
	CHECK64(attr_args64[1] == 501 && attr_args64[2] == 5);
	CHECK64((int64_t) call64(UNIX64_SYS_ACCESS, (uintptr_t) user_buffer,
		UNIX64_ACCESS_EFFECTIVE | 1, 0, 0, 0) == -13 && real_ids64 == 1 && attr_args64[2] == 1);
	CHECK64((int64_t) call64(UNIX64_SYS_ACCESS, (uintptr_t) user_buffer, 8, 0, 0, 0) == -22);
	stat_attr64.mode = 0;
	CHECK64((int64_t) call64(UNIX64_SYS_ACCESS, (uintptr_t) user_buffer, 2, 0, 0, 0) == -13);
	CHECK64(attr_args64[0] == (UNIX64_S_IFDIR | 0755) && attr_args64[1] == 0);
	stat_flags64 = FILE_VOLUME_READONLY64;
	CHECK64((int64_t) call64(UNIX64_SYS_ACCESS, (uintptr_t) user_buffer, 2, 0, 0, 0) == -30);
	/* CHMOD and CHOWN by path and descriptor; a file without a node has none. */
	CHECK64((int64_t) call64(UNIX64_SYS_CHMOD, (uintptr_t) user_buffer, 04711, 0, 0, 0) == -1);
	CHECK64(attr_args64[0] == 04711 && attr_args64[1] == VFS_KEEP64 && attr_args64[2] == VFS_KEEP64);
	CHECK64((int64_t) call64(UNIX64_SYS_CHOWN, (uintptr_t) user_buffer, 7, UINT32_MAX, 0, 0) == -1);
	CHECK64(attr_args64[0] == VFS_KEEP64 && attr_args64[1] == 7 && attr_args64[2] == VFS_KEEP64);
	CHECK64((int64_t) call64(UNIX64_SYS_CHMOD, (uintptr_t) user_buffer, 010000, 0, 0, 0) == -22);
	CHECK64((int64_t) call64(UNIX64_SYS_CHOWN, (uintptr_t) user_buffer, 1ULL << 32, 0, 0, 0) == -22);
	CHECK64((int64_t) call64(UNIX64_SYS_FCHMOD, 3, 0600, 0, 0, 0) == -95);
	CHECK64((int64_t) call64(UNIX64_SYS_FCHOWN, 63, 0, 0, 0, 0) == -9);
	/* Consoles report a character device without a backend call. */
	int calls = checked_calls64;

	CHECK64(stat_call64(UNIX64_SYS_FSTAT, 1, &wire) == 0);
	CHECK64(wire.mode == (UNIX64_S_IFCHR | 0666) && wire.links == 1 && wire.size == 0);
	CHECK64(wire.inode == VFS_TTY_IDENTITY64 && wire.special_device == wire.inode);
	CHECK64(wire.blocks == 0 && wire.reserved[0] == 0 && checked_calls64 == calls);
	/* Failures leave the output untouched and precede backend work. */
	CHECK64(stat_call64(UNIX64_SYS_FSTAT, 9, &wire) == -9);
	CHECK64(stat_call64(UNIX64_SYS_FSTAT, 1ULL << 32 | 3, &wire) == -9);
	CHECK64(wire.size == (int64_t) 0xa5a5a5a5a5a5a5a5ULL);
	CHECK64((int64_t) call64(UNIX64_SYS_FSTAT, 3, 0, 0, 0, 0) == -14);
	/* A NULL path is EFAULT, never an FSTAT of fd 0. */
	CHECK64((int64_t) call64(UNIX64_SYS_STAT, 0, (uintptr_t) user_buffer + 256,
		0, 0, 0) == -14);
	user_buffer[0] = 0;
	CHECK64(stat_call64(UNIX64_SYS_STAT, (uintptr_t) user_buffer, &wire) == -2);
	CHECK64(checked_calls64 == calls);
	checked_error64 = -5;
	CHECK64(stat_call64(UNIX64_SYS_FSTAT, 3, &wire) == -5);
	CHECK64(wire.size == (int64_t) 0xa5a5a5a5a5a5a5a5ULL);
	checked_error64 = 0;
	CHECK64(held_mutex64 == NULL && !irq_off64 && abi_error == 0 && pins64 == 0);
	return 0;
}

/* UNIX OPEN, STAT and TRUNCATE resolve paths through the VFS; FSTAT doesn't. */
static int test_unix_paths_use_vfs64(void)
{
	struct UNIX_STAT64 wire;
	int opens, stats;

	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	opens = vfs_opens64;
	stats = vfs_stats64;
	CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer, 0, 0, 0, 0) == 3);
	CHECK64(vfs_opens64 == opens + 1 && strcmp(opened_name, "app.txt") == 0);
	truncate_by_path64 = 1;
	CHECK64(call64(UNIX64_SYS_TRUNCATE, (uintptr_t) user_buffer, 0, 0, 0, 0) == 0);
	truncate_by_path64 = 0;
	CHECK64(vfs_opens64 == opens + 2);
	CHECK64(stat_call64(UNIX64_SYS_STAT, (uintptr_t) user_buffer, &wire) == 0);
	CHECK64(stat_call64(UNIX64_SYS_FSTAT, 3, &wire) == 0);
	CHECK64(vfs_stats64 == stats + 1 && vfs_opens64 == opens + 2);
	/* A path longer than the FAT name buffer (once -ENAMETOOLONG) reaches
	 * the VFS whole.
	 */
	memset(user_buffer, 'a', 300);
	user_buffer[0] = '/';
	user_buffer[150] = '/';
	user_buffer[300] = 0;
	CHECK64(stat_call64(UNIX64_SYS_STAT, (uintptr_t) user_buffer, &wire) == 0);
	CHECK64(vfs_stats64 == stats + 2);
	/* A node-backed OFD keeps its node until the last alias closes; path
	 * TRUNCATE drops its private reference; legacy FAT calls refuse it.
	 */
	memcpy(user_buffer, "app.txt", 8);
	node_open64 = 1;
	CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer, 0, 0, 0, 0) == 4);
	CHECK64(call64(UNIX64_SYS_DUP2, 4, 5, 0, 0, 0) == 5 && file_node64.references == 1);
	truncate_by_path64 = 1;
	CHECK64(call64(UNIX64_SYS_TRUNCATE, (uintptr_t) user_buffer, 0, 0, 0, 0) == 0);
	truncate_by_path64 = node_open64 = 0;
	CHECK64(file_node64.references == 1 && call64(SYS_SEEK, 4, 0, 0, 0, 0) == ERROR64);
	CHECK64(call64(UNIX64_SYS_CLOSE, 4, 0, 0, 0, 0) == 0 && file_node64.references == 1);
	CHECK64(call64(UNIX64_SYS_CLOSE, 5, 0, 0, 0, 0) == 0 && file_node64.references == 0);
	CHECK64(held_mutex64 == NULL && !irq_off64 && abi_error == 0 && pins64 == 0);
	return 0;
}

static int test_unix_cwd64(void)
{
	char *output = (char *) user_buffer + 256;

	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	chdir_error64 = chdir_calls64 = 0;
	/* A fresh process reports "/"; a short buffer is ERANGE and untouched. */
	memset(output, 0xa5, 8);
	CHECK64((int64_t) call64(UNIX64_SYS_GETCWD, (uintptr_t) output, 1, 0, 0, 0) == -34);
	CHECK64((int64_t) call64(UNIX64_SYS_GETCWD, (uintptr_t) output, 0, 0, 0, 0) == -34);
	CHECK64((unsigned char) output[0] == 0xa5);
	CHECK64(call64(UNIX64_SYS_GETCWD, (uintptr_t) output, 2, 0, 0, 0) == 2);
	CHECK64(memcmp(output, "/", 2) == 0 && (unsigned char) output[2] == 0xa5);
	CHECK64((int64_t) call64(UNIX64_SYS_GETCWD, 0, 2, 0, 0, 0) == -14);
	/* CHDIR snapshots the path and hands the process's pair to the VFS. */
	CHECK64(call64(UNIX64_SYS_CHDIR, (uintptr_t) user_buffer, 0, 0, 0, 0) == 0);
	CHECK64(chdir_calls64 == 1 && strcmp(opened_name, "app.txt") == 0 && name_error == 0);
	CHECK64(process.cwd == &cwd_node64 && cwd_node64.references == 1);
	CHECK64((int64_t) call64(UNIX64_SYS_GETCWD, (uintptr_t) output, 4, 0, 0, 0) == -34);
	CHECK64(call64(UNIX64_SYS_GETCWD, (uintptr_t) output, 64, 0, 0, 0) == 5);
	CHECK64(strcmp(output, "/sub") == 0);
	chdir_error64 = -20;
	CHECK64((int64_t) call64(UNIX64_SYS_CHDIR, (uintptr_t) user_buffer, 0, 0, 0, 0) == -20);
	chdir_error64 = 0;
	CHECK64((int64_t) call64(UNIX64_SYS_CHDIR, 0, 0, 0, 0, 0) == -14);
	user_buffer[0] = 0;
	CHECK64((int64_t) call64(UNIX64_SYS_CHDIR, (uintptr_t) user_buffer, 0, 0, 0, 0) == -2);
	CHECK64(chdir_calls64 == 2 && process.cwd == &cwd_node64);
	/* Path calls receive the working directory (the VFS stubs assert it). */
	struct UNIX_STAT64 wire;
	int stats = vfs_stats64;

	memcpy(user_buffer, "rel", 4);
	CHECK64(stat_call64(UNIX64_SYS_STAT, (uintptr_t) user_buffer, &wire) == 0);
	CHECK64(vfs_stats64 == stats + 1);
	process_files_close64(&process, 0);
	CHECK64(process.cwd == NULL && process.cwd_path[0] == 0 && cwd_node64.references == 0);
	CHECK64(held_mutex64 == NULL && !irq_off64 && abi_error == 0 && pins64 == 0);
	return 0;
}

static int test_unix_names64(void)
{
	char *second = (char *) user_buffer + 256;

	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	change_calls64 = change_error64 = 0;
	/* MKDIR and RMDIR drop trailing slashes from the kernel snapshot. */
	memcpy(user_buffer, "d//", 4);
	CHECK64(call64(UNIX64_SYS_MKDIR, (uintptr_t) user_buffer, 0777, 0, 0, 0) == 0);
	CHECK64(change_op64 == VFS_MKDIR64 && strcmp(opened_name, "d") == 0 && name_error == 0);
	CHECK64(change_mode64 == 0777);
	/* The umask takes bits off what is created, whatever asks for it. */
	CHECK64(call64(UNIX64_SYS_UMASK, 07027, 0, 0, 0, 0) == 0);
	CHECK64(call64(UNIX64_SYS_MKDIR, (uintptr_t) user_buffer, 01777, 0, 0, 0) == 0);
	CHECK64(change_mode64 == 01750);
	CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer, UNIX64_OPEN_WRONLY |
		UNIX64_OPEN_CREAT, 0777, 0, 0) == 3 && opened_mode64 == 0640);
	CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer, UNIX64_OPEN_WRONLY |
		UNIX64_OPEN_CREAT | UNIX64_OPEN_MODE, 0777, 0, 0) == 4 && opened_mode64 == 0750);
	CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer, UNIX64_OPEN_MODE, 0777, 0, 0) == 5);
	CHECK64(opened_mode64 == 0 && call64(UNIX64_SYS_UMASK, 0, 0, 0, 0, 0) == 027);
	capture_name64(opened_name, "d");
	CHECK64(change_target64[0] == '\0' && strcmp((char *) user_buffer, "d//") == 0);
	CHECK64(call64(UNIX64_SYS_RMDIR, (uintptr_t) user_buffer, 0, 0, 0, 0) == 0);
	CHECK64(change_op64 == VFS_RMDIR64 && strcmp(opened_name, "d") == 0);
	memcpy(user_buffer, "//", 3);
	CHECK64(call64(UNIX64_SYS_RMDIR, (uintptr_t) user_buffer, 0, 0, 0, 0) == 0);
	CHECK64(strcmp(opened_name, "/") == 0);
	memcpy(user_buffer, "f/", 3);
	CHECK64(call64(UNIX64_SYS_UNLINK, (uintptr_t) user_buffer, 0, 0, 0, 0) == 0);
	CHECK64(change_op64 == VFS_UNLINK64 && strcmp(opened_name, "f/") == 0);
	/* RENAME and LINK snapshot both paths. */
	memcpy(second, "g", 2);
	CHECK64(call64(UNIX64_SYS_RENAME, (uintptr_t) user_buffer, (uintptr_t) second, 0, 0, 0) == 0);
	CHECK64(change_op64 == VFS_RENAME64 && strcmp(opened_name, "f/") == 0);
	CHECK64(strcmp(change_target64, "g") == 0 && name_error == 0);
	CHECK64(call64(UNIX64_SYS_LINK, (uintptr_t) user_buffer, (uintptr_t) second, 0, 0, 0) == 0);
	CHECK64(change_op64 == VFS_LINK64 && strcmp(change_target64, "g") == 0);
	change_error64 = -18;
	CHECK64((int64_t) call64(UNIX64_SYS_LINK, (uintptr_t) user_buffer, (uintptr_t) second,
		0, 0, 0) == -18);
	/* Bad or empty paths never reach the VFS. */
	CHECK64((int64_t) call64(UNIX64_SYS_RENAME, (uintptr_t) user_buffer, 0, 0, 0, 0) == -14);
	CHECK64((int64_t) call64(UNIX64_SYS_UNLINK, 0, 0, 0, 0, 0) == -14);
	second[0] = '\0';
	CHECK64((int64_t) call64(UNIX64_SYS_LINK, (uintptr_t) user_buffer, (uintptr_t) second,
		0, 0, 0) == -2);
	user_buffer[0] = 0;
	CHECK64((int64_t) call64(UNIX64_SYS_MKDIR, (uintptr_t) user_buffer, 0, 0, 0, 0) == -2);
	CHECK64(change_calls64 == 8);
	CHECK64(held_mutex64 == NULL && !irq_off64 && abi_error == 0 && pins64 == 0);
	return 0;
}

static int test_unix_reservation64(void)
{
	reset64();
	for (uint64_t number = 0x100; number <= 0x1ff; number++) {
		CHECK64((int64_t) call64(number, 37, UINT64_MAX, UINT64_MAX, 0, 0) == -38);
	}
	CHECK64(process.exited == 0 && open_calls == 0 && checked_calls64 == 0);
	CHECK64(write_calls == 0 && console_writes == 0 && console_reads == 0);
	CHECK64(call64(0xff, 0, 0, 0, 0, 0) == ERROR64);
	CHECK64(call64(0x200, 0, 0, 0, 0, 0) == ERROR64);
	CHECK64(call64(0x100000100UL, 0, 0, 0, 0, 0) == ERROR64);
	return 0;
}

/* What a sibling thread may do while an open sleeps. */
static void open_race64(void)
{
	int fd = -1;

	opening64 = NULL;
	assert(process.files[3].reserved && !process.files[3].used);
	assert(process_fd_close64(&process, 3) == -9);
	assert(process_file_dup264(&process, 1, 3) == -16);
	assert(process_file_dup64(&process, 1, 3, 0, &fd) == 0 && fd == 4);
	assert(process_file_open_path64(&process, "other", 0, PROCESS_FILE_READ64, 0, &fd) == 0);
	assert(fd == 5);
}

static int test_unix_reserved64(void)
{
	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	opening64 = open_race64;
	CHECK64(call64(UNIX64_SYS_OPEN, (uintptr_t) user_buffer, 0, 0, 0, 0) == 3);
	CHECK64(process.files[3].used && !process.files[3].reserved);
	CHECK64(process.files[3].shared != process.files[5].shared);
	CHECK64(call64(UNIX64_SYS_CLOSE, 3, 0, 0, 0, 0) == 0);
	return 0;
}

static int test_unix_signals64(void)
{
	static const struct { uint64_t number, expected[3]; } calls[] = {
		{UNIX64_SYS_SIGACTION, {11, 22, 33}}, {UNIX64_SYS_SIGMASK, {11, 22, 1}},
		{UNIX64_SYS_KILL, {11, 22, 3}}, {UNIX64_SYS_SETPGID, {11, 22, 4}},
		{UNIX64_SYS_GETPGID, {11, 0, 5}}, {UNIX64_SYS_SETSID, {0, 0, 6}},
		{UNIX64_SYS_GETSID, {11, 0, 7}}, {UNIX64_SYS_THREAD_KILL, {11, 22, 8}},
		{UNIX64_SYS_SIGPENDING, {0, 0, 9}}, {UNIX64_SYS_MMAP, {11, 22, 11}},
		{UNIX64_SYS_MUNMAP, {11, 22, 12}}, {UNIX64_SYS_MPROTECT, {11, 22, 13}},
		{UNIX64_SYS_ITIMER, {11, 22, 14}}, {UNIX64_SYS_MSYNC, {11, 22, 15}},
		{UNIX64_SYS_CREDENTIALS, {11, 0, 16}}, {UNIX64_SYS_SET_IDS, {11, 22, 17}},
		{UNIX64_SYS_SET_GROUPS, {11, 22, 18}},
	};

	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	for (size_t i = 0; i < sizeof(calls) / sizeof(calls[0]); i++) {
		credentials_begun64 = 0;
		CHECK64(call64(calls[i].number, 11, 22, 33, 44, 55) == 5 && credentials_begun64 == 1);
		CHECK64(memcmp(signal_args64, calls[i].expected, sizeof(signal_args64)) == 0);
	}
	interrupted64[0] = 0;
	struct INTERRUPT_FRAME64 frame = {
		.rax = UNIX64_SYS_THREAD_CREATE, .rdi = 11, .rsi = 22, .rdx = 33, .r10 = 44,
	};

	CHECK64(syscall_entry64(&frame, NULL) == 0 && frame.rax == 5 && signal_args64[2] == 10);
	CHECK64(call64(UNIX64_SYS_THREAD_EXIT, 55, 0, 0, 0, 0) == UNIX64_SYS_THREAD_EXIT);
	CHECK64(last_action == 1 && thread_flag64 == 55 && !process.exited);
	process.thread.tid = 71;
	CHECK64(call64(UNIX64_SYS_THREAD_ID, 0, 0, 0, 0, 0) == 71);
	/* EINTR, and only it, is remembered with the call that got it. */
	CHECK64(interrupted64[0] == 0);
	CHECK64((int64_t) call64(UNIX64_SYS_SIGSUSPEND, 9, 0, 0, 0, 0) == -4);
	CHECK64(interrupted64[0] == UNIX64_SYS_SIGSUSPEND && interrupted64[1] == 9);
	return 0;
}

static struct UNIX_FILE64 *pipe_ends64[2];
static unsigned char pipe_data64[3 * PIPE64_CAPACITY + 77], pipe_sink64[sizeof(pipe_data64)];
static size_t pipe_drained64;

static int peer_write64(void)
{
	assert(pipe_ends64[1]->ops->write(pipe_ends64[1], "late", 4) == 4);
	return 0;
}

static int peer_drain64(void)
{
	int64_t count = pipe_ends64[0]->ops->read(pipe_ends64[0],
		pipe_sink64 + pipe_drained64, 10000);

	assert(count > 0);
	pipe_drained64 += (size_t) count;
	return 0;
}

static int peer_signal64(void) { return -4; }
static int peer_close_reader64(void) { return process_fd_close64(&process, 3); }
/* A sibling closes the reader's descriptor and puts another file there. */
static int peer_replaces_reader64(void)
{
	assert(process_fd_close64(&process, 3) == 0);
	assert(process_file_dup264(&process, 4, 3) == 0);
	return peer_write64();
}
static int peer_close_writer64(void) { return process_fd_close64(&process, 4); }

static int64_t pipe64(uint64_t flags)
{
	int64_t status = (int64_t) call64(UNIX64_SYS_PIPE, (uintptr_t) user_buffer, flags, 0, 0, 0);
	int32_t fds[2];

	if (status != 0) { return status; }
	memcpy(fds, user_buffer, sizeof(fds));
	assert(fds[0] == 3 && fds[1] == 4);
	pipe_ends64[0] = process.files[3].shared;
	pipe_ends64[1] = process.files[4].shared;
	return 0;
}

static int64_t pipe_io64(uint64_t number, uint64_t fd, uint64_t size)
{
	return (int64_t) call64(number, fd, (uintptr_t) user_buffer, size, 0, 0);
}

static int test_unix_pipe64(void)
{
	static struct PROCESS64 owners[PIPE64_MAX / 15 + 2];
	struct UNIX_STAT64 stat;
	int fds[2] = {99, 99};

	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	/* Refusals leave neither descriptor nor OFD behind. */
	CHECK64(pipe64(4) == -22);
	CHECK64((int64_t) call64(UNIX64_SYS_PIPE, 0, 0, 0, 0, 0) == -14);
	readonly64 = 1; CHECK64(pipe64(0) == -14); readonly64 = 0;
	pipe_alloc_fail64 = 1; CHECK64(pipe64(0) == -12); pipe_alloc_fail64 = 0;
	CHECK64(!process.files[3].used && !process.files[4].used);

	CHECK64(pipe64(UNIX64_PIPE_CLOEXEC | UNIX64_PIPE_NONBLOCK) == 0);
	CHECK64(process.files[3].cloexec && process.files[4].cloexec);
	CHECK64(call64(UNIX64_SYS_FCNTL, 3, UNIX64_F_GETFL, 0, 0, 0) ==
		(UNIX64_FL_RDONLY | UNIX64_FL_NONBLOCK));
	CHECK64(call64(UNIX64_SYS_FCNTL, 4, UNIX64_F_GETFL, 0, 0, 0) ==
		(UNIX64_FL_WRONLY | UNIX64_FL_NONBLOCK));
	CHECK64(call64(UNIX64_SYS_FSTAT, 3, (uintptr_t) user_buffer, 0, 0, 0) == 0);
	memcpy(&stat, user_buffer, sizeof(stat));
	CHECK64(stat.mode == (UNIX64_S_IFIFO | 0600) && stat.size == 0);
	CHECK64((int64_t) call64(UNIX64_SYS_SEEK, 3, 0, 0, 0, 0) == -29);
	CHECK64((int64_t) call64(UNIX64_SYS_ISATTY, 3, 0, 0, 0, 0) == -25);
	CHECK64(pipe_io64(UNIX64_SYS_READ, 4, 1) == -9 && pipe_io64(UNIX64_SYS_WRITE, 3, 1) == -9);
	CHECK64((int64_t) call64(SYS_FILE, FILE_FSTAT64, 3, (uintptr_t) user_buffer, 0, 0) < 0);

	/* A read takes what there is; empty is EAGAIN, a sleep, or EINTR. */
	memcpy(user_buffer, "hello", 5);
	CHECK64(pipe_io64(UNIX64_SYS_WRITE, 4, 5) == 5);
	memset(user_buffer, 0, 16);
	CHECK64(pipe_io64(UNIX64_SYS_READ, 3, 2) == 2 && memcmp(user_buffer, "he", 2) == 0);
	CHECK64(pipe_io64(UNIX64_SYS_READ, 3, 16) == 3 && memcmp(user_buffer, "llo", 3) == 0);
	CHECK64(pipe_io64(UNIX64_SYS_READ, 3, 0) == 0);
	CHECK64(pipe_io64(UNIX64_SYS_READ, 3, 16) == -11);
	CHECK64(call64(UNIX64_SYS_FCNTL, 3, UNIX64_F_SETFL, 0, 0, 0) == 0);
	pipe_peer64 = peer_signal64;
	CHECK64(pipe_io64(UNIX64_SYS_READ, 3, 16) == -4);
	pipe_peer64 = peer_write64;
	CHECK64(pipe_io64(UNIX64_SYS_READ, 3, 16) == 4 && memcmp(user_buffer, "late", 4) == 0);

	/* A sleeping read keeps the file it began with, and only until it ends. */
	CHECK64(call64(UNIX64_SYS_DUP2, 3, 5, 0, 0, 0) == 5);
	pipe_peer64 = peer_replaces_reader64;
	CHECK64(pipe_io64(UNIX64_SYS_READ, 3, 16) == 4 && memcmp(user_buffer, "late", 4) == 0);
	CHECK64(process.files[3].shared == pipe_ends64[1] && pipe_ends64[0]->references == 1);
	CHECK64(call64(UNIX64_SYS_DUP2, 5, 3, 0, 0, 0) == 3);
	CHECK64(call64(UNIX64_SYS_CLOSE, 5, 0, 0, 0, 0) == 0);

	/* Up to 4096 bytes go in whole or not at all; more may go in part. */
	const struct PROCESS_FILE_OPS64 *ops = pipe_ends64[1]->ops;
	size_t fill = PIPE64_CAPACITY - 100;

	for (size_t i = 0; i < sizeof(pipe_data64); i++) {
		pipe_data64[i] = (unsigned char) (i * 7 + i / 251);
	}
	CHECK64(ops->write(pipe_ends64[1], pipe_data64, fill) == (int64_t) fill);
	CHECK64(ops->write(pipe_ends64[1], pipe_data64 + fill, PIPE64_ATOMIC) == -11);
	CHECK64(ops->write(pipe_ends64[1], pipe_data64 + fill, PIPE64_ATOMIC + 1) == 100);
	CHECK64(ops->write(pipe_ends64[1], pipe_data64, 1) == -11);
	CHECK64(ops->read(pipe_ends64[0], pipe_sink64, sizeof(pipe_sink64)) == PIPE64_CAPACITY);
	CHECK64(memcmp(pipe_sink64, pipe_data64, PIPE64_CAPACITY) == 0);

	/* A blocking write outlasts the capacity, in order, across the wrap. */
	CHECK64(call64(UNIX64_SYS_FCNTL, 4, UNIX64_F_SETFL, 0, 0, 0) == 0);
	memset(pipe_sink64, 0, sizeof(pipe_sink64));
	pipe_peer64 = peer_drain64; pipe_drained64 = 0;
	CHECK64(ops->write(pipe_ends64[1], pipe_data64, sizeof(pipe_data64)) ==
		sizeof(pipe_data64));
	while (pipe_drained64 < sizeof(pipe_data64)) { (void) peer_drain64(); }
	CHECK64(pipe_drained64 == sizeof(pipe_data64));
	CHECK64(memcmp(pipe_sink64, pipe_data64, sizeof(pipe_data64)) == 0);
	/* An interruption after progress reports the progress. */
	pipe_peer64 = peer_signal64;
	CHECK64(ops->write(pipe_ends64[1], pipe_data64, sizeof(pipe_data64)) == PIPE64_CAPACITY);
	CHECK64(ops->write(pipe_ends64[1], pipe_data64, 1) == -4);

	/* Losing the last reader wakes and fails a writer, not one before it. */
	CHECK64(call64(UNIX64_SYS_DUP2, 3, 5, 0, 0, 0) == 5);
	CHECK64(call64(UNIX64_SYS_CLOSE, 5, 0, 0, 0, 0) == 0);
	CHECK64(ops->write(pipe_ends64[1], pipe_data64, 1) == -4);
	pipe_peer64 = peer_close_reader64; sent64 = 0;
	CHECK64(pipe_io64(UNIX64_SYS_WRITE, 4, 1) == -32 && sent64 == UNIX64_SIGPIPE);
	CHECK64(pipe_io64(UNIX64_SYS_WRITE, 4, 1) == -32);
	CHECK64(call64(UNIX64_SYS_CLOSE, 4, 0, 0, 0, 0) == 0);

	/* A reused pipe starts empty. EOF needs every writer gone, data first. */
	CHECK64(pipe64(0) == 0);
	CHECK64(call64(UNIX64_SYS_DUP2, 4, 5, 0, 0, 0) == 5);
	memcpy(user_buffer, "end", 3);
	CHECK64(pipe_io64(UNIX64_SYS_WRITE, 5, 3) == 3);
	CHECK64(call64(UNIX64_SYS_CLOSE, 5, 0, 0, 0, 0) == 0);
	CHECK64(pipe_io64(UNIX64_SYS_READ, 3, 16) == 3);
	pipe_peer64 = peer_close_writer64;
	CHECK64(pipe_io64(UNIX64_SYS_READ, 3, 16) == 0 && pipe_io64(UNIX64_SYS_READ, 3, 16) == 0);
	CHECK64(call64(UNIX64_SYS_CLOSE, 3, 0, 0, 0, 0) == 0);

	/* One free slot is not enough, and a failure returns both OFDs. */
	struct PROCESS64 *last = &owners[PIPE64_MAX / 15 + 1];

	for (int i = 0; i < PIPE64_MAX; i++) {
		CHECK64(process_file_pipe64(&owners[i / 15], 0, 0, fds) == 0);
		CHECK64(fds[0] == i % 15 * 2 && fds[1] == fds[0] + 1);
	}
	CHECK64(process_file_pipe64(last, 0, 0, fds) == -23 && !last->files[0].used);
	process_files_close64(&owners[2], 0);
	CHECK64(process_file_pipe64(last, 0, 0, fds) == 0 && fds[0] == 0 && fds[1] == 1);
	for (int fd = 2; fd < PROCESS64_MAX_FILES - 1; fd++) {
		CHECK64(process_file_dup264(last, 0, fd) == 0);
	}
	CHECK64(process_file_pipe64(last, 0, 0, fds) == -24);
	for (size_t i = 0; i < sizeof(owners) / sizeof(owners[0]); i++) {
		process_files_close64(&owners[i], 0);
	}
	CHECK64(!irq_off64 && pins64 == 0 && abi_error == 0);
	return 0;
}

static int64_t socket_call64(uint64_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d)
{
	return (int64_t) call64(number, a, b, c, d, 0);
}

static int64_t socket_pair64(void)
{
	return socket_call64(UNIX64_SYS_SOCKETPAIR, UNIX64_AF_LOCAL, UNIX64_SOCK_STREAM, 0,
		(uintptr_t) user_buffer);
}

/* What fails for want of anything leaves nothing behind: tests/
 * unix_socket_probe64.c has the rest.
 */
static int test_unix_socket64(void)
{
	int32_t fds[2];
	int newfd;

	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	CHECK64(socket_call64(UNIX64_SYS_SOCKET, 9, UNIX64_SOCK_STREAM, 0, 0) == -97);
	CHECK64(socket_call64(UNIX64_SYS_SOCKET, UNIX64_AF_LOCAL, 9, 0, 0) == -94);
	CHECK64(socket_call64(UNIX64_SYS_SOCKET, UNIX64_AF_LOCAL, UNIX64_SOCK_STREAM, 9, 0) == -93);
	CHECK64(socket_call64(UNIX64_SYS_SOCKETPAIR, UNIX64_AF_LOCAL, UNIX64_SOCK_STREAM, 0, 0) ==
		-14);
	CHECK64(socket_call64(UNIX64_SYS_LISTEN, 0, 1, 0, 0) == -88);
	CHECK64(socket_call64(UNIX64_SYS_LISTEN, 31, 1, 0, 0) == -9);
	readonly64 = 1; CHECK64(socket_pair64() == -14); readonly64 = 0;
	CHECK64(socket_pair64() == 0);
	memcpy(fds, user_buffer, sizeof(fds));
	CHECK64(fds[0] == 3 && fds[1] == 4);
	CHECK64(call64(UNIX64_SYS_CLOSE, 3, 0, 0, 0, 0) == 0);
	CHECK64(call64(UNIX64_SYS_CLOSE, 4, 0, 0, 0, 0) == 0);
	/* One descriptor is too few, many times over: no socket, pipe or OFD goes. */
	for (int fd = 3; fd < PROCESS64_MAX_FILES - 1; fd++) {
		CHECK64(process_file_dup64(&process, 0, 0, 0, &newfd) == 0 && newfd == fd);
	}
	for (int i = 0; i < 300; i++) {
		CHECK64(socket_pair64() == -24 && !process.files[PROCESS64_MAX_FILES - 1].used);
	}
	for (int fd = 3; fd < PROCESS64_MAX_FILES - 1; fd++) {
		CHECK64(call64(UNIX64_SYS_CLOSE, (uint64_t) fd, 0, 0, 0, 0) == 0);
	}
	for (int i = 0; i < 300; i++) {
		CHECK64(socket_pair64() == 0);
		CHECK64(call64(UNIX64_SYS_CLOSE, 3, 0, 0, 0, 0) == 0);
		CHECK64(call64(UNIX64_SYS_CLOSE, 4, 0, 0, 0, 0) == 0);
	}
	CHECK64(!irq_off64 && pins64 == 0 && abi_error == 0);
	return 0;
}

static int64_t poll64(struct UNIX_POLL64 *entries, uint64_t count, int64_t timeout,
	const uint64_t *mask)
{
	int64_t result;

	memcpy(user_buffer, entries, count * sizeof(*entries));
	if (mask != NULL) { memcpy(user_buffer + 40, mask, sizeof(*mask)); }
	result = (int64_t) call64(UNIX64_SYS_POLL, (uintptr_t) user_buffer, count,
		(uint64_t) timeout, mask != NULL ? (uintptr_t) user_buffer + 40 : 0, 0);
	memcpy(entries, user_buffer, count * sizeof(*entries));
	return result;
}

static int test_unix_poll64(void)
{
	const int16_t both = UNIX64_POLLIN | UNIX64_POLLOUT;
	struct UNIX_POLL64 entries[4] = {{3, both, 9}, {4, both, 9}, {-1, both, 9}, {9, 0, 9}};
	const uint64_t mask = 0x55;

	reset64();
	process.state = PROCESS_RUNNING64;
	process.memory->abi = UNIX64_ABI_VERSION;
	CHECK64(pipe64(0) == 0);
	CHECK64(poll64(entries, 4, -1, NULL) == 2 && entries[0].results == 0);
	CHECK64(entries[1].results == UNIX64_POLLOUT && entries[2].results == 0);
	CHECK64(entries[3].results == UNIX64_POLLNVAL);
	/* Nothing: at once, after the time and a tick, or once there is data. */
	poll_ticks64 = 1000; unix_wait_tick64(poll_ticks64);
	pipe_peer64 = NULL; polls64 = 0;
	CHECK64(poll64(entries, 1, 0, NULL) == 0 && polls64 == 0);
	CHECK64(poll64(entries, 1, 11, NULL) == 0 && poll_ticks64 == 1003 && polls64 == 2);
	CHECK64(poll64(entries, 0, 10, NULL) == 0 && poll_ticks64 == 1005);
	pipe_peer64 = peer_write64;
	CHECK64(poll64(entries, 1, -1, &mask) == 1 && entries[0].results == UNIX64_POLLIN);
	CHECK64(mask_begun64 == mask && !mask_active64);
	entries[0].events = UNIX64_POLLOUT;
	pipe_peer64 = peer_signal64;
	CHECK64(poll64(entries, 1, -1, &mask) == -4 && mask_active64);
	mask_active64 = 0;
	/* Resumed after a stop, it keeps its start. */
	process.thread.signals.poll_again = 1; process.thread.signals.poll_start = poll_ticks64;
	poll_ticks64 += 5; unix_wait_tick64(poll_ticks64);
	pipe_peer64 = NULL; polls64 = 0;
	CHECK64(poll64(entries, 1, 40, NULL) == 0 && polls64 == 0 && !process.thread.signals.poll_again);
	/* Full enough that an atomic write would wait; then ends that are gone. */
	CHECK64(pipe_ends64[1]->ops->write(pipe_ends64[1], pipe_data64,
		PIPE64_CAPACITY - PIPE64_ATOMIC - 3) == PIPE64_CAPACITY - PIPE64_ATOMIC - 3);
	CHECK64(poll64(entries + 1, 1, 0, NULL) == 0);
	CHECK64(pipe_ends64[0]->ops->read(pipe_ends64[0], pipe_sink64, 1) == 1);
	CHECK64(poll64(entries + 1, 1, 0, NULL) == 1 && entries[1].results == UNIX64_POLLOUT);
	entries[0].events = UNIX64_POLLIN;
	CHECK64(peer_close_writer64() == 0 && poll64(entries, 1, -1, NULL) == 1);
	CHECK64(entries[0].results == (UNIX64_POLLIN | UNIX64_POLLHUP));
	CHECK64(peer_close_reader64() == 0 && pipe64(0) == 0 && peer_close_reader64() == 0);
	entries[1].events = 0;
	CHECK64(poll64(entries + 1, 1, -1, NULL) == 1 && entries[1].results == UNIX64_POLLERR);
	CHECK64(peer_close_writer64() == 0);
	/* Bad arguments wait for nothing. */
	CHECK64((int64_t) call64(UNIX64_SYS_POLL, (uintptr_t) user_buffer, 33, 0, 0, 0) == -22);
	CHECK64((int64_t) call64(UNIX64_SYS_POLL, 0, 1, 0, 0, 0) == -14);
	CHECK64((int64_t) call64(UNIX64_SYS_POLL, 0, 0, 0, 8, 0) == -14);
	readonly64 = 1; CHECK64(poll64(entries, 1, 0, NULL) == -14); readonly64 = 0;
	CHECK64(!irq_off64 && pins64 == 0 && abi_error == 0);
	return 0;
}

static int test_open_ownership64(void)
{
	static struct PROCESS64 owners[PROCESS_FILE_POOL64 / PROCESS64_MAX_FILES];
	const unsigned int count = sizeof(owners) / sizeof(owners[0]);
	const unsigned int capacity = PROCESS_FILE_POOL64;
	int fd = 99;

	reset64();
	opening_process64 = &process; opening_fd64 = 3;
	open_result = create_result = 0;
	for (unsigned int i = 0; i <= capacity; i++) {
		CHECK64((int64_t) call64(SYS_OPEN, (uintptr_t) user_buffer, O_CREAT, 0, 0, 0) == -2);
		CHECK64(!process.files[3].used && !process.files[3].shared);
	}
	open_result = create_result = 1; truncate_result = -1;
	for (unsigned int i = 0; i <= capacity; i++) {
		CHECK64((int64_t) call64(SYS_OPEN, (uintptr_t) user_buffer, O_TRUNC, 0, 0, 0) == -2);
		CHECK64(!process.files[3].used && !process.files[3].shared);
	}
	truncate_result = 0;
	CHECK64(call64(SYS_OPEN, (uintptr_t) user_buffer, 0, 0, 0, 0) == 3);
	CHECK64(process.files[3].shared->references == 1 && !process.files[3].cloexec);
	CHECK64(call64(SYS_CLOSE, 3, 0, 0, 0, 0) == 0);
	/* More failures than pool slots must still leave room for a later open. */
	checked_error64 = -5;
	for (unsigned int i = 0; i <= capacity; i++) {
		CHECK64(process_file_open64(&process, "app.txt", 0, PROCESS_FILE_READ64, 1, &fd) == -5);
		CHECK64(fd == 99 && !process.files[3].used && !process.files[3].shared);
	}
	checked_error64 = 0;
	CHECK64(process_file_open64(&process, "app.txt", 0, PROCESS_FILE_READ64, 1, &fd) == 0 && fd == 3);
	struct UNIX_FILE64 *shared = process.files[3].shared;

	CHECK64(shared->references == 1 && shared->handle.pos == 11);
	CHECK64(process_file_inherit64(&process, &owners[0]) == 0);
	CHECK64(owners[0].files[3].shared == shared && shared->references == 2);
	process_files_close64(&process, 1);
	CHECK64(shared->references == 1 && owners[0].files[3].cloexec);
	process_files_close64(&owners[0], 0);
	CHECK64(shared->references == 0);

	/* Fill the pool. */
	process_files_close64(&process, 0);
	for (unsigned int i = 0; i < count; i++) {
		opening_process64 = &owners[i];
		for (int slot = 0; slot < PROCESS64_MAX_FILES; slot++) {
			opening_fd64 = slot;
			CHECK64(process_file_open64(&owners[i], "app.txt", 0, PROCESS_FILE_READ64, 0, &fd) == 0);
			CHECK64(fd == slot && owners[i].files[slot].shared->references == 1);
		}
	}
	int calls = checked_calls64;

	opening_process64 = &process; opening_fd64 = 0; fd = 99;
	CHECK64(process_file_open64(&process, "app.txt", 0, PROCESS_FILE_READ64, 0, &fd) == -23);
	CHECK64(fd == 99 && !process.files[0].used && checked_calls64 == calls);
	CHECK64(process_file_stdio64(&process, process.console) == -23);
	CHECK64(!process.files[0].used && !process.files[1].used);
	CHECK64(process_file_open64(&owners[0], "app.txt", 0, PROCESS_FILE_READ64, 0, &fd) == -24);
	CHECK64(fd == 99 && checked_calls64 == calls);
	uint32_t legacy_calls = open_calls + create_calls + truncate_calls;

	CHECK64((int64_t) call64(SYS_OPEN, (uintptr_t) user_buffer, O_CREAT, 0, 0, 0) == -3);
	CHECK64(!process.files[3].used && !process.files[3].shared);
	CHECK64(open_calls + create_calls + truncate_calls == legacy_calls);
	process_file_close64(&owners[0].files[3]);
	CHECK64(process_file_open64(&process, "app.txt", 0, PROCESS_FILE_READ64, 0, &fd) == 0 && fd == 0);
	CHECK64(process.files[0].shared->references == 1);
	opening_process64 = NULL;
	process_files_close64(&process, 0);
	for (unsigned int i = 0; i < count; i++) {
		process_files_close64(&owners[i], 0);
	}
	CHECK64(!irq_off64);
	return 0;
}

int main(void)
{
	CHECK64(test_unix_reservation64() == 0);
	CHECK64(test_unix_bridge64() == 0);
	CHECK64(test_unix_open_write64() == 0);
	CHECK64(test_unix_ftruncate64() == 0);
	CHECK64(test_unix_truncate64() == 0);
	CHECK64(test_unix_paths_use_vfs64() == 0);
	CHECK64(test_unix_cwd64() == 0);
	CHECK64(test_unix_names64() == 0);
	CHECK64(test_unix_fsync64() == 0);
	CHECK64(test_unix_pio64() == 0);
	CHECK64(test_unix_stat64() == 0);
	CHECK64(test_unix_fcntl64() == 0);
	CHECK64(test_unix_dupfd64() == 0);
	CHECK64(test_unix_dup264() == 0);
	CHECK64(test_unix_signals64() == 0);
	CHECK64(test_unix_reserved64() == 0);
	CHECK64(test_unix_pipe64() == 0);
	CHECK64(test_unix_socket64() == 0);
	CHECK64(test_unix_poll64() == 0);
	CHECK64(test_unix_seek64() == 0);
	CHECK64(test_file_ops64() == 0);
	CHECK64(test_unix_wait64() == 0);
	CHECK64(test_copy_boundary64() == 0);
	CHECK64(test_checked_files64() == 0);
	CHECK64(test_open64() == 0);
	CHECK64(test_name_snapshot64() == 0);
	CHECK64(test_files64() == 0);
	CHECK64(test_tty64() == 0);
	CHECK64(test_dispatch_and_heap64() == 0);
	CHECK64(test_open_ownership64() == 0);
	return 0;
}
