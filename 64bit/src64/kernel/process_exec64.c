#include <arch/platform64.h>
#include <console64.h>
#include <elf64_loader.h>
#include <kstring64.h>
#include <mtask64.h>
#include <process64.h>
#include <process_file64.h>
#include <tty64.h>
#include <uapi/unix64.h>
#include <user_access64.h>
#include <vfs64.h>

#define EXEC_BYTES64 65536U
#define EXEC_VECTOR64 256U

struct EXEC_ARGS64 {
	char path[VFS_PATH_MAX64];
	char bytes[EXEC_BYTES64];
	size_t offsets[2][EXEC_VECTOR64];
	size_t count[2];
	size_t used;
};

static int snapshot_vector64(struct EXEC_ARGS64 *args, const void *vector, unsigned int which)
{
	uintptr_t base = (uintptr_t) vector;

	if (vector == NULL) { return 0; }
	for (size_t i = 0; i <= EXEC_VECTOR64; i++) {
		uintptr_t pointer;
		size_t offset = i * sizeof(pointer);
		int64_t length;

		if (offset > UINTPTR_MAX - base ||
			copy_from_user64(&pointer, (const void *) (base + offset), sizeof(pointer)) != 0) {
			return -14;
		}
		if (pointer == 0) { return 0; }
		if (i == EXEC_VECTOR64 || args->used == EXEC_BYTES64) { return -7; }
		length = copy_string_from_user64(args->bytes + args->used,
			EXEC_BYTES64 - args->used, (const char *) pointer);
		if (length < 0) { return length == -36 ? -7 : (int) length; }
		args->offsets[which][i] = args->used;
		args->used += (size_t) length + 1;
		args->count[which]++;
		if ((args->count[0] + args->count[1] + 2) * sizeof(pointer) >
			EXEC_BYTES64 - args->used) { return -7; }
	}
	return -7;
}

static int initial_stack64(struct PROCESS_IMAGE64 *image, const struct EXEC_ARGS64 *args)
{
	size_t path_size = strlen(args->path) + 1;
	size_t payload, words;
	uintptr_t strings, execfn, random, sp;
	uintptr_t alias = image->stack_storage.kernel_address;
	uint64_t *out;
	static uint64_t nonce64;
	uint64_t seed, irq;

	if (args->used > EXEC_BYTES64 || args->count[0] > EXEC_VECTOR64 ||
		args->count[1] > EXEC_VECTOR64 || path_size > VFS_PATH_MAX64 ||
		image->stack.size > UINTPTR_MAX - image->stack.base) { return -7; }
	payload = args->used + path_size + 16;
	words = 1 + args->count[0] + 1 + args->count[1] + 1 + 32;
	if (payload > image->stack.size || words * 8 > image->stack.size - payload) { return -7; }
	strings = image->stack.base + image->stack.size - payload;
	execfn = strings + args->used;
	random = execfn + path_size;
	sp = (strings - words * 8) & ~(uintptr_t) 15;
	if (sp < image->stack.base) { return -7; }
	const struct UNIX_CREDENTIALS64 *user = credentials64_current();
	uint64_t aux[][2] = {
		{3, image->phdr}, {4, 56}, {5, image->phnum}, {6, USER_PAGE_SIZE64},
		{7, 0}, {9, image->entry}, {11, user->uid[UNIX64_ID_REAL]},
		{12, user->uid[UNIX64_ID_EFFECTIVE]}, {13, user->gid[UNIX64_ID_REAL]},
		{14, user->gid[UNIX64_ID_EFFECTIVE]},
		{16, 0}, {23, 0}, {25, random}, {26, 0}, {31, execfn}, {0, 0}
	};

	irq = platform_irq_save64();
	seed = ++nonce64 ^ 0x9e3779b97f4a7c15ULL;
	platform_irq_restore64(irq);
	memcpy((void *) (alias + strings - image->stack.base), args->bytes, args->used);
	memcpy((void *) (alias + execfn - image->stack.base), args->path, path_size);
	/* Bring-up canary bytes only, NOT cryptographic entropy or an ASLR seed.
	 * Authentication must acquire real entropy before relying on AT_RANDOM.
	 */
	for (unsigned int i = 0; i < 16; i++) {
		seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
		*(uint8_t *) (alias + random - image->stack.base + i) = (uint8_t) seed;
	}
	out = (uint64_t *) (alias + sp - image->stack.base);
	*out++ = args->count[0];
	for (unsigned int which = 0; which < 2; which++) {
		for (size_t i = 0; i < args->count[which]; i++) {
			*out++ = strings + args->offsets[which][i];
		}
		*out++ = 0;
	}
	memcpy(out, aux, sizeof(aux));
	image->initial_rsp = sp;
	return 0;
}

/* The image is copied whole, so the file closes before the switch and a
 * later write or unlink cannot change the running program.
 * A set-ID program that would change an ID is refused rather than run without.
 */
static int load_image64(struct PROCESS64 *process, struct PROCESS_IMAGE64 *image,
	const char *path)
{
	const struct UNIX_CREDENTIALS64 *self = credentials64_current();
	struct UNIX_FILE64 file;
	struct VFS_ATTR64 attr = {0};
	int status = process_file_open_private64(process, &file, path, FD64_OPEN_EXEC64);

	/* exec reports a directory as EACCES. */
	if (status != 0) { return status == -21 ? -13 : status; }
	if (file.node != NULL) { status = vfs_attr64(file.node, &attr); }
	if (((attr.mode & UNIX64_S_ISUID) && attr.uid != self->uid[UNIX64_ID_EFFECTIVE]) ||
		((attr.mode & UNIX64_S_ISGID) && attr.gid != self->gid[UNIX64_ID_EFFECTIVE])) {
		status = -95;
	}
	if (status == 0) { status = elf64_prepare_unix64(&file, image); }
	process_file_close_private64(&file);
	return status;
}

static int prepare_unix64(struct PROCESS64 *process, struct PROCESS_IMAGE64 *image,
	const struct EXEC_ARGS64 *args)
{
	int status = address_space_create64(&image->space);

	if (status == 0) { status = load_image64(process, image, args->path); }
	if (status != 0) { return status; }
	status = user_backing_alloc64(&image->stack_storage, USER_STACK_END64 - USER_STACK_BASE64);
	if (status == 0) {
		status = user_backing_alloc64(&image->heap_storage, UNIX_HEAP_SIZE64);
	}
	if (status != 0) { return status; }
	image->stack = (struct PROCESS64_RANGE) {USER_STACK_BASE64, image->stack_storage.size};
	image->heap = (struct PROCESS64_RANGE) {UNIX_HEAP_BASE64, image->heap_storage.size};
	image->stack_backing = image->stack_storage.kernel_address;
	image->heap_backing = image->heap_storage.kernel_address;
	image->heap_next = UNIX_HEAP_BASE64;
	status = initial_stack64(image, args);
	if (status == 0) {
		status = address_space_map_backing64(image->space, image->stack.base,
			&image->stack_storage, 0, image->stack.size, USER_READ64 | USER_WRITE64);
	}
	if (status == 0) {
		status = address_space_map_backing64(image->space, image->heap.base,
			&image->heap_storage, 0, image->heap.size, USER_READ64 | USER_WRITE64);
	}
	return status;
}

/* Kernel arguments never pass through a user pointer. The snapshot is
 * larger than the console task stack and follows the normal exec unwind.
 */
int process64_prepare_init64(struct PROCESS64 *process)
{
	struct EXEC_ARGS64 *args;
	uintptr_t bytes;
	int status = align_up_checked64(sizeof(*args), USER_PAGE_SIZE64, &bytes);

	if (status == 0) { status = user_backing_alloc64(&process->exec_storage, bytes); }
	if (status != 0) { return status; }
	args = (struct EXEC_ARGS64 *) process->exec_storage.kernel_address;
	memcpy(args->path, "/bin/init", sizeof("/bin/init"));
	memcpy(args->bytes, "init", sizeof("init"));
	args->count[0] = 1;
	args->count[1] = 0;
	args->offsets[0][0] = 0;
	args->used = sizeof("init");
	status = prepare_unix64(process, process->memory, args);
	if (status != 0) { return status; }
	process->thread.initial_rsp = process->memory->initial_rsp;
	return user_backing_free64(&process->exec_storage);
}

/* Exec has the spare image bank and exec_storage to itself. */
static int exec_claim64(struct PROCESS64 *process)
{
	uint64_t irq = platform_irq_save64();
	int status = 0;

	while (process->exec_thread != NULL && status == 0) {
		status = process64_wait_on64(&process->exec_thread);
	}
	if (status == 0) { process->exec_thread = process64_current_thread(); }
	platform_irq_restore64(irq);
	return status;
}

static void exec_release64(struct PROCESS64 *process)
{
	uint64_t irq = platform_irq_save64();

	process->exec_thread = NULL;
	process->exec_alone = 0;
	process64_wake_on64(&process->exec_thread);
	platform_irq_restore64(irq);
}

int process64_exec_commit64(struct PROCESS_IMAGE64 *next, struct TTY64 *tty)
{
	struct PROCESS64 *process = process64_current();
	struct PROCESS_IMAGE64 *old = process->memory;
	struct TASK64 *task = task_now64();
	uint64_t irq = platform_irq_save64();
	int status = console64_close_requested(process->console) || process->exited ? -4 :
		address_space_replace64(old->space, next->space);

	if (status == 0) {
		process->memory = next;
		process->thread.exited = 0;
		process->thread.signals.blocked = process->exec_blocked;
		signal64_exec(process);
		process->credentials.uid[UNIX64_ID_SAVED] =
			process->credentials.uid[UNIX64_ID_EFFECTIVE];
		process->credentials.gid[UNIX64_ID_SAVED] =
			process->credentials.gid[UNIX64_ID_EFFECTIVE];
		process->execed = 1;
		process->thread.initial_rsp = next->initial_rsp;
		process->thread.initial_argc = 0;
		process->thread.initial_argv = 0;
		task->context.thread_pointer = 0;
		task->context.readonly_thread_pointer = 0;
		platform_user_tls64(0);
		process_files_close64(process, 1);
		if (tty != NULL) { process_file_set_terminal64(process, tty); }
	}
	platform_irq_restore64(irq);
	if (status == 0) { console64_tty_attach(process->console, tty); }
	if (tty != NULL) { tty64_put(tty); }
	/* Failed retirement is retained in the inactive bank, not reported as a
	 * failed exec after committing. The next exec/exit retries it once.
	 */
	(void) process64_release_image(status == 0 ? old : next);
	(void) user_backing_free64(&process->exec_storage);
	exec_release64(process);
	return status;
}

/* Every other thread leaves. Only the first thread may enter the new image: it
 * owns the process ID and the kernel stack the process ends on.
 */
static int exec_alone64(struct PROCESS64 *process, struct PROCESS_IMAGE64 *next)
{
	struct PROCESS_THREAD64 *self = process64_current_thread();
	uint64_t irq = platform_irq_save64();
	int handed = self != &process->thread;

	process->exec_blocked = self->signals.blocked;
	if (process->thread_count != 0) {
		process->exec_alone = 1;
		process64_wake_threads64(process);
	}
	if (handed) {
		/* What was sent to this thread stays with the program. */
		process->signals.pending |= self->signals.pending;
		process->exec_next = next;
		self->exited = 1;
	}
	while (!handed && process->thread_count != 0) {
		if (task_sleep_prepare64(self->task) != 0 || task_sleep_commit64(self->task) != 0) {
			__builtin_trap();
		}
	}
	platform_irq_restore64(irq);
	return handed;
}

int process64_execve_user64(const char *path, const void *argv, const void *envp)
{
	struct PROCESS64 *process = process64_current();
	struct PROCESS_IMAGE64 *next, *old;
	struct EXEC_ARGS64 *args;
	struct TTY64 *tty = NULL;
	uintptr_t bytes;
	int status;
	int64_t length;

	if (process == NULL || process->state != PROCESS_RUNNING64) { return -22; }
	status = exec_claim64(process);
	if (status != 0) { return status; }
	old = process->memory;
	next = old == &process->images[0] ? &process->images[1] : &process->images[0];
	status = process64_release_image(next);
	if (status == 0) { status = user_backing_free64(&process->exec_storage); }
	if (status == 0) { status = align_up_checked64(sizeof(*args), USER_PAGE_SIZE64, &bytes); }
	if (status == 0) { status = user_backing_alloc64(&process->exec_storage, bytes); }
	if (status != 0) { exec_release64(process); return status; }
	args = (struct EXEC_ARGS64 *) process->exec_storage.kernel_address;
	length = copy_string_from_user64(args->path, sizeof(args->path), path);
	status = length < 0 ? (int) length : length == 0 ? -2 : 0;
	if (status == 0) { status = snapshot_vector64(args, argv, 0); }
	if (status == 0) { status = snapshot_vector64(args, envp, 1); }
	if (status == 0) { status = prepare_unix64(process, next, args); }
	/* The console's first UNIX program gets a terminal and its session. */
	if (status == 0 && old->abi != UNIX64_ABI_VERSION && process->console != NULL) {
		tty = tty64_create(process->sid, process->pgid);
		if (tty == NULL) { status = -23; }
	}
	if (status != 0) {
		(void) process64_release_image(next);
		(void) user_backing_free64(&process->exec_storage);
		exec_release64(process);
		return status;
	}
	return exec_alone64(process, next) ? PROCESS64_EXEC_HANDED :
		process64_exec_commit64(next, tty);
}

int process64_set_tls64(uintptr_t pointer)
{
	struct PROCESS64 *process = process64_current();
	uint64_t irq;

	if (process == NULL || process->state != PROCESS_RUNNING64 || (pointer & 15) != 0 ||
		!process64_user_write_valid((void *) pointer, 16)) { return -14; }
	irq = platform_irq_save64();
	task_now64()->context.thread_pointer = pointer;
	platform_user_tls64(pointer);
	platform_irq_restore64(irq);
	return 0;
}
