#ifndef MOWKOW64_PROCESS_FILE_FIXTURE64_H
#define MOWKOW64_PROCESS_FILE_FIXTURE64_H

static void file_duplicates64(void)
{
	struct PROCESS64 process = {0};
	int fd = -1;

	install_file_fixture64(&process, 3, 7, 1);
	assert(process_file_dup64(&process, 3, 4, 0, &fd) == 0 && fd == 4);
	struct UNIX_FILE64 *shared = process.files[3].shared;

	assert(shared && shared->references == 2);
	assert(process.files[4].shared == shared && !process.files[4].cloexec);
	assert(shared->handle.pos == 7);
	shared->handle.pos = 19;
	assert(process.files[4].shared->handle.pos == 19);
	assert(process_file_dup264(&process, 3, 3) == 0);
	assert(process.files[3].cloexec && shared->references == 2);
	assert(process_file_dup264(&process, 3, 4) == 0 && shared->references == 2);
	assert(process_file_dup64(&process, 3, 6, 1, &fd) == 0 && fd == 6);
	assert(process.files[6].cloexec);
	assert(process_file_dup64(&process, 3, 3, 0, &fd) == 0 && fd == 5);
	for (int next = 7; next < PROCESS64_MAX_FILES; next++) {
		assert(process_file_dup64(&process, 3, 3, 0, &fd) == 0 && fd == next);
	}
	fd = 99;
	assert(process_file_dup64(&process, 3, 3, 0, &fd) == -24 && fd == 99);
	for (int next = 8; next < PROCESS64_MAX_FILES; next++) {
		assert(process_fd_close64(&process, next) == 0);
	}
	assert(shared->references == 5);
	process_files_close64(&process, 1);
	assert(!process.files[3].used && !process.files[6].used);
	assert(shared->references == 3 && process.files[4].used);

	/* Replace a different OFD and leave another alias of the old one alive. */
	install_file_fixture64(&process, 3, 41, 0);
	assert(process_file_dup264(&process, 3, 6) == 0);
	struct UNIX_FILE64 *other = process.files[3].shared;

	assert(other != shared && other->references == 2);
	process.files[6].cloexec = 1;
	assert(process_file_dup264(&process, 4, 6) == 0);
	assert(!process.files[6].cloexec && process.files[6].shared == shared);
	assert(other->references == 1 && other->handle.pos == 41);
	assert(shared->references == 4 && shared->handle.pos == 19);
	assert(process_file_dup264(&process, 4, 3) == 0);
	assert(other->references == 0 && shared->references == 5);

	/* Bad source and exhausted reference count cannot close the target. */
	assert(process_file_dup264(&process, -1, 3) == -9);
	assert(process_file_dup264(&process, 4, PROCESS64_MAX_FILES) == -9);
	shared->references = ~0U;
	assert(process_file_dup264(&process, 4, 3) == -75);
	assert(process.files[3].shared == shared && shared->references == ~0U);
	shared->references = 5;
	process_files_close64(&process, 0);
	assert(shared->references == 0);
	assert(process_file_dup264(&process, 3, 3) == -9);
	fd = 99;
	assert(process_file_dup64(&process, 3, 3, 0, &fd) == -9 && fd == 99);
	assert(process_file_dup64(&process, 3, -1, 0, &fd) == -22);
	assert(process_file_dup64(&process, 3, 3, 2, &fd) == -22);
	assert(process_file_dup64(&process, 3, 3, 0, NULL) == -22);
	assert(process_file_dup264(NULL, 3, 4) == -22);
	assert(!irq_off64);
}

static void file_cloexec64(void)
{
	struct PROCESS64 parent = {0}, child = {0};
	int value = 99;

	install_file_fixture64(&parent, 3, 17, 0);
	assert(process_file_dup264(&parent, 3, 4) == 0);
	assert(process_file_set_cloexec64(&parent, 3, 1) == 0);
	assert(process_file_inherit64(&parent, &child) == 0);
	struct UNIX_FILE64 *shared = parent.files[3].shared;

	assert(shared->references == 4);
	assert(process_file_get_cloexec64(&child, 3, &value) == 0 && value == 1);
	assert(process_file_set_cloexec64(&child, 3, 0) == 0);
	assert(process_file_set_cloexec64(&child, 4, 1) == 0);
	assert(process_file_get_cloexec64(&parent, 3, &value) == 0 && value == 1);
	assert(process_file_get_cloexec64(&parent, 4, &value) == 0 && value == 0);
	assert(process_file_get_cloexec64(&child, 3, &value) == 0 && value == 0);
	assert(process_file_set_cloexec64(&child, 4, 2) == -22);
	assert(process_file_get_cloexec64(&child, 4, &value) == 0 && value == 1);
	assert(shared->references == 4 && shared->handle.pos == 17);
	process_files_close64(&child, 1);
	process_files_close64(&parent, 1);
	assert(child.files[3].used && !child.files[4].used);
	assert(!parent.files[3].used && parent.files[4].used);
	assert(shared->references == 2);

	value = 99;
	const int invalid[] = {-1, 0, 2, 3, PROCESS64_MAX_FILES};

	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++) {
		assert(process_file_get_cloexec64(&parent, invalid[i], &value) == -9);
		assert(value == 99);
		assert(process_file_set_cloexec64(&parent, invalid[i], 1) == -9);
	}
	assert(process_file_get_cloexec64(NULL, 4, &value) == -22 && value == 99);
	assert(process_file_get_cloexec64(&parent, 4, NULL) == -22);
	assert(process_file_set_cloexec64(NULL, 4, 1) == -22);
	assert(process_file_set_cloexec64(&parent, 4, -1) == -22);
	assert(process_file_get_cloexec64(&parent, 4, &value) == 0 && value == 0);
	process_files_close64(&parent, 0);
	process_files_close64(&child, 0);
	assert(shared->references == 0 && !irq_off64);
}

/* /dev/tty: the calling process's console, both ways as access bits allow. */
static void console_open64(void)
{
	struct PROCESS64 process = {0};
	struct TASK64 task = {.process = &process};
	struct TASK64 *saved = current_task64;
	struct UNIX_FILE64 shared = {.references = 1, .flags = PROCESS_FILE_READ64};
	struct PROCESS64_FILE file = {.used = 1, .shared = &shared};
	struct FILE_INFO64 info;

	current_task64 = &task;
	process.sid = process.pgid = 5;
	assert(process_file_console64(&shared) == -6 && shared.ops == NULL);

	struct TTY64 *tty = tty64_create(5, 5);

	assert(process_file_terminal64(&(struct PROCESS64_FILE) {0}) == NULL);
	assert(process_file_console64(&shared) == 0 && process_file_terminal64(&file) == tty);
	assert(tty->references == 2);
	assert(process_file_tty64(&file) && process_file_check64(&file, 0) == 0);
	assert(process_file_check64(&file, 1) == -9);
	shared.flags |= PROCESS_FILE_WRITE64;
	assert(process_file_check64(&file, 1) == 0);
	assert(process_file_stat64(&file, &info) == 0 && info.flags64 == FILE_DEVICE64);
	assert(info.identity64 == VFS_TTY_IDENTITY64);
	process_file_close64(&file);
	tty64_put(tty);
	assert(tty->references == 0);
	current_task64 = saved;
}

/* The first UNIX image turns console streams, and only them, into a terminal. */
static void stdio_terminal64(void)
{
	struct PROCESS64 process = {.sid = 5, .pgid = 5};
	struct TTY64 *tty = tty64_create(5, 5);

	assert(process_file_stdio64(&process, (struct CONSOLE64 *) &console_tokens64[0]) == 0);
	install_file_fixture64(&process, 3, 7, 0);
	assert(process_file_terminal64(&process.files[0]) == NULL);
	process_file_set_terminal64(&process, tty);
	/* One OFD for input, one that stdout and stderr share. */
	assert(tty->references == 3 && process_file_terminal64(&process.files[3]) == NULL);
	for (int fd = 0; fd < 3; fd++) {
		assert(process_file_terminal64(&process.files[fd]) == tty);
		assert(process_file_tty64(&process.files[fd]));
	}
	process_files_close64(&process, 0);
	assert(tty->references == 1);
	tty64_put(tty);
}

static void stdio_cloexec64(void)
{
	struct PROCESS64 parent = {0}, child = {0};
	struct CONSOLE64 *console = (struct CONSOLE64 *) &console_tokens64[0];
	int value = 99, fd = -1;

	assert(process_file_get_cloexec64(&parent, 0, &value) == -9 && value == 99);
	assert(process_file_set_cloexec64(&parent, 0, 1) == -9);
	assert(process_file_stdio64(NULL, console) == -22);
	assert(process_file_stdio64(&parent, NULL) == -22 && !parent.files[0].used);
	assert(process_file_stdio64(&parent, console) == 0);
	struct UNIX_FILE64 *input = parent.files[0].shared, *output = parent.files[1].shared;

	/* One read-only input OFD; stdout and stderr share one write-only OFD. */
	assert(input != NULL && output != NULL && input != output);
	assert(parent.files[2].shared == output && input->console == console);
	assert(input->references == 1 && output->references == 2);
	assert(process_file_check64(&parent.files[0], 0) == 0);
	assert(process_file_check64(&parent.files[0], 1) == -9);
	assert(process_file_check64(&parent.files[2], 1) == 0);
	assert(process_file_check64(&parent.files[2], 0) == -9);
	for (fd = 0; fd < 3; fd++) {
		assert(process_file_tty64(&parent.files[fd]));
		assert(process_file_get_cloexec64(&parent, fd, &value) == 0 && value == 0);
		assert(process_file_set_cloexec64(&parent, fd, 1) == 0);
	}
	assert(process_file_set_cloexec64(&parent, 1, 0) == 0);
	assert(process_fd_close64(&parent, 2) == 0 && output->references == 1);
	assert(!process_file_tty64(&parent.files[2]));
	assert(process_file_check64(&parent.files[2], 1) == -9);
	assert(process_file_inherit64(&parent, &child) == 0);
	assert(input->references == 2 && output->references == 2 && !child.files[2].used);
	assert(process_file_get_cloexec64(&child, 0, &value) == 0 && value == 1);
	assert(process_file_set_cloexec64(&child, 0, 0) == 0);
	assert(process_file_set_cloexec64(&child, 1, 1) == 0);
	value = 99;
	assert(process_file_get_cloexec64(&child, 2, &value) == -9 && value == 99);
	assert(process_file_set_cloexec64(&child, 2, 0) == -9);
	/* Stdio is an ordinary slot: dup takes the lowest free FD, even below 3. */
	assert(process_file_dup64(&child, 1, 0, 0, &fd) == 0 && fd == 2);
	assert(child.files[2].shared == output && output->references == 3);
	process_files_close64(&parent, 1);
	process_files_close64(&child, 1);
	assert(!parent.files[0].used && parent.files[1].used);
	assert(child.files[0].used && !child.files[1].used && child.files[2].used);
	assert(input->references == 1 && output->references == 2);
	process_files_close64(&parent, 0);
	process_files_close64(&child, 0);
	assert(input->references == 0 && output->references == 0);
	for (fd = 0; fd < 3; fd++) {
		assert(!child.files[fd].cloexec && child.files[fd].shared == NULL);
	}
	assert(!irq_off64);
}

static void file_pool_exhaustion64(void)
{
	struct PROCESS64 process = {0};
	struct PROCESS64 other = {0};
	struct PROCESS64_FILE held[sizeof(open_files64) / sizeof(open_files64[0])] = {0};
	int fd = 99;

	/* Fill the actual fixed OFD pool, keeping each reference for cleanup. */
	uint64_t irq = platform_irq_save64();

	for (size_t i = 0; i < sizeof(held) / sizeof(held[0]); i++) {
		held[i].used = 1;
		held[i].shared = allocate_file64(PROCESS_FILE_READ64 | PROCESS_FILE_WRITE64);
		assert(held[i].shared != NULL);
	}
	process.files[3] = held[0]; process.files[4] = held[1];
	memset(&held[0], 0, 2 * sizeof(held[0]));
	platform_irq_restore64(irq);
	process.files[3].shared->handle.pos = 17;
	process.files[4].shared->handle.pos = 23;
	process.files[4].cloexec = 1;
	/* Dup needs no new OFD, even with every pool entry reserved. */
	assert(process_file_dup64(&process, 3, 5, 0, &fd) == 0 && fd == 5);
	irq = platform_irq_save64();
	assert(allocate_file64(PROCESS_FILE_READ64 | PROCESS_FILE_WRITE64) == NULL);
	platform_irq_restore64(irq);
	assert(process_file_dup264(&process, 3, 4) == 0);
	assert(process.files[4].shared->handle.pos == 17 && !process.files[4].cloexec);
	assert(process.files[3].shared->references == 3);
	/* Replacing the last reference to the old target makes one slot reusable. */
	irq = platform_irq_save64();
	held[0].shared = allocate_file64(PROCESS_FILE_READ64 | PROCESS_FILE_WRITE64);
	assert(held[0].shared != NULL && held[0].shared->handle.pos == 0);
	platform_irq_restore64(irq);
	/* Stdio needs two OFDs; a partial reservation is returned to the pool. */
	struct CONSOLE64 *console = (struct CONSOLE64 *) &console_tokens64[0];

	assert(process_file_stdio64(&other, console) == -23 && !other.files[0].used);
	process_file_close64(&held[2]);
	assert(process_file_stdio64(&other, console) == -23 && !other.files[0].used);
	irq = platform_irq_save64();
	held[2].shared = allocate_file64(PROCESS_FILE_READ64 | PROCESS_FILE_WRITE64);
	assert(held[2].shared != NULL);
	platform_irq_restore64(irq);
	process_files_close64(&process, 0);
	for (size_t i = 0; i < sizeof(held) / sizeof(held[0]); i++) {
		process_file_close64(&held[i]);
	}
	for (size_t i = 0; i < sizeof(open_files64) / sizeof(open_files64[0]); i++) {
		assert(open_files64[i].references == 0);
	}
	assert(!irq_off64);
}

#endif
