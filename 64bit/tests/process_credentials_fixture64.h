#ifndef MOWKOW64_PROCESS_CREDENTIALS_FIXTURE64_H
#define MOWKOW64_PROCESS_CREDENTIALS_FIXTURE64_H

#define KEEP_ID64 0xffffffffULL

static void ids64(const uint32_t ids[3], uint32_t real, uint32_t effective, uint32_t saved)
{
	assert(ids[0] == real && ids[1] == effective && ids[2] == saved);
}

static void set_ids_test64(struct PROCESS64 *process)
{
	const uint32_t *uid = process->credentials.uid, *gid = process->credentials.gid;
	uint32_t *user = (uint32_t *) (process->memory->stack_backing), wire[17] = {7, 8, 9};
	void *address = (void *) process->memory->stack.base;
	struct UNIX_CREDENTIALS64 seen;

	credentials64_begin();
	assert(credentials64_set_ids(2, 1, 1, 1) == -22);
	assert(credentials64_set_ids(0, 1ULL << 32, 1, 1) == -22);
	memcpy(user, wire, sizeof(wire));
	assert(credentials64_set_groups(17, address) == -22 && credentials64_set_groups(1, NULL) == -14);
	user[2] = UINT32_MAX;
	assert(credentials64_set_groups(3, address) == -22);
	assert(credentials64_set_groups(2, address) == 0 && process->credentials.group_count == 2);
	assert(process->credentials.groups[1] == 8 && process->credentials.groups[2] == 0);
	/* Root goes anywhere, and keeps root as long as one ID is. */
	assert(credentials64_set_ids(1, 200, 201, 202) == 0); ids64(gid, 200, 201, 202);
	assert(credentials64_set_ids(0, 100, 101, 0) == 0); ids64(uid, 100, 101, 0);
	/* This call began as root and is still that. */
	assert(credentials64_current()->uid[1] == 0 && credentials64_set_groups(0, NULL) == 0);
	assert(process->credentials.group_count == 0);
	credentials64_begin();
	assert(credentials64_current()->uid[1] == 101 && credentials64_set_groups(0, NULL) == -1);
	assert(credentials64_get(address) == 0 && credentials64_get(NULL) == -14);
	memcpy(&seen, user, sizeof(seen));
	assert(memcmp(&seen, &process->credentials, sizeof(seen)) == 0);
	assert(credentials64_set_ids(0, 100, 102, KEEP_ID64) == -1); ids64(uid, 100, 101, 0);
	assert(credentials64_set_ids(1, KEEP_ID64, 199, KEEP_ID64) == -1);
	assert(credentials64_set_ids(1, 201, KEEP_ID64, KEEP_ID64) == 0); ids64(gid, 201, 201, 202);
	assert(credentials64_set_ids(1, KEEP_ID64, 202, KEEP_ID64) == 0); ids64(gid, 201, 202, 202);
	assert(credentials64_set_ids(0, KEEP_ID64, 0, KEEP_ID64) == 0); ids64(uid, 100, 0, 0);
	/* A real ID of 0 alone is no privilege. */
	assert(credentials64_set_ids(0, 0, 101, 101) == 0);
	assert(credentials64_set_ids(0, KEEP_ID64, 55, KEEP_ID64) == -1);
	assert(credentials64_set_ids(0, KEEP_ID64, 0, KEEP_ID64) == 0); ids64(uid, 0, 0, 101);
	assert(credentials64_set_ids(0, 100, 100, 100) == 0); ids64(uid, 100, 100, 100);
	assert(credentials64_set_ids(0, KEEP_ID64, 0, KEEP_ID64) == -1);
	assert(credentials64_set_ids(0, KEEP_ID64, KEEP_ID64, KEEP_ID64) == 0);
}

static void kill_test64(struct PROCESS64 *self, struct PROCESS64 *other)
{
	static const struct { uint32_t real, effective, target, saved; int allowed; } cases[] = {
		{0, 0, 5, 5, 1}, {5, 0, 6, 6, 1}, {0, 5, 6, 6, 0}, {5, 5, 6, 6, 0}, {5, 5, 5, 6, 1},
		{5, 5, 6, 5, 1}, {6, 5, 6, 0, 1}, {5, 5, 0, 0, 0}, {5, 6, 6, 6, 1},
	};

	other->pgid = 77; self->sid = other->sid = 3;
	for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		int expected = cases[i].allowed ? 0 : -1;

		self->credentials.uid[0] = cases[i].real; self->credentials.uid[1] = cases[i].effective;
		other->credentials.uid[0] = cases[i].target;
		other->credentials.uid[1] = 99; other->credentials.uid[2] = cases[i].saved;
		credentials64_begin();
		other->signals.pending = 0;
		assert(signal64_kill(other->pid, UNIX64_SIGTERM) == expected);
		assert(signal64_kill(-77, UNIX64_SIGTERM) == expected && signal64_kill(-1, 0) == expected);
		assert(process64_signal_send64(other->pid) == (cases[i].allowed ? -22 : -1));
		assert(!other->signals.pending == !cases[i].allowed);
		assert(signal64_kill(other->pid, UNIX64_SIGCONT) == 0);
		other->sid = 4;
		assert(signal64_kill(other->pid, UNIX64_SIGCONT) == expected);
		other->sid = 3;
	}
	/* One of a group is enough. */
	self->credentials.uid[0] = self->credentials.uid[1] = 5;
	credentials64_begin();
	other->credentials.uid[0] = other->credentials.uid[2] = 6;
	other->pgid = self->pgid;
	assert(signal64_kill(0, 0) == 0 && signal64_kill(other->pid, 0) == -1);
	/* The kernel asks nobody. */
	other->signals.pending = 0;
	assert(signal64_send_group(other->pgid, UNIX64_SIGHUP) == 0 && other->signals.pending != 0);
}

static void credentials_test64(void)
{
	struct PROCESS64 *process = NULL, *other = NULL;
	struct TASK64 task = {0};
	size_t empty = live_pages64;

	fixture64(); assert(prepare64(&process) == 0 && prepare64(&other) == 0);
	assert(credentials64_current()->uid[1] == 0 && process->umask == 022);
	process->state = PROCESS_RUNNING64; process->thread.task = &task;
	task.process = process; current_task64 = &task;
	irq_off64 = 1; assert(address_space_activate64(process->memory->space) == 0); irq_off64 = 0;
	process->credentials.uid[1] = 11; process->credentials.gid[1] = 12;
	credentials64_begin();
	unix_fixture64(); assert(exec_fixture64(process) == 0);
	ids64(process->credentials.uid, 0, 11, 11); ids64(process->credentials.gid, 0, 12, 12);
	const uint64_t *aux = (const uint64_t *) (process->memory->stack_backing +
		process->memory->initial_rsp - process->memory->stack.base);
	uint64_t found[32] = {0};

	for (int nulls = 0; nulls < 2; aux++) { nulls += *aux == 0; }
	for (; aux[0] != 0; aux += 2) { if (aux[0] < 32) { found[aux[0]] = aux[1]; } }
	assert(found[11] == 0 && found[12] == 11 && found[13] == 0 && found[14] == 12);
	memset(&process->credentials, 0, sizeof(process->credentials));
	set_ids_test64(process);
	other->memory->abi = UNIX64_ABI_VERSION;
	other->state = PROCESS_RUNNING64;
	other->started = 1;
	kill_test64(process, other);
	other->state = process->state = PROCESS_READY64;
	irq_off64 = 1; assert(address_space_activate64(NULL) == 0); irq_off64 = 0;
	task.process = NULL; process->thread.task = NULL;
	process->started = other->started = 0;
	assert(process64_discard_prepared(&process) == 0 && process64_discard_prepared(&other) == 0);
	assert(live_pages64 == empty);
	current_task64 = NULL;
}

#endif
