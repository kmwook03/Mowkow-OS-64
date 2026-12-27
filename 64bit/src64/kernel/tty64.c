/* Terminal line discipline, settings and job control. */
#include <arch/platform64.h>
#include <kstring64.h>
#include <pty64.h>
#include <signal64.h>
#include <tty64.h>
#include <unix_wait64.h>
#include <user_access64.h>
#include <utf864.h>
#include <vfs64.h>

#define TTY_END64 0x100

#define IFLAGS64 (UNIX64_INLCR | UNIX64_IGNCR | UNIX64_ICRNL | UNIX64_IXON | UNIX64_IXANY | \
	UNIX64_IXOFF | UNIX64_IUTF8)
#define OFLAGS64 (UNIX64_OPOST | UNIX64_ONLCR)
#define LFLAGS64 (UNIX64_ISIG | UNIX64_ICANON | UNIX64_ECHO | UNIX64_ECHOE | UNIX64_ECHOK | \
	UNIX64_ECHONL | UNIX64_NOFLSH | UNIX64_TOSTOP | UNIX64_ECHOCTL | UNIX64_IEXTEN)

static struct TTY64 ttys64[TTY64_MAX];

static const struct UNIX_TERMIOS64 defaults64 = {
	.iflag = UNIX64_ICRNL | UNIX64_IXON | UNIX64_IUTF8,
	.oflag = UNIX64_OPOST | UNIX64_ONLCR,
	.cflag = UNIX64_CS8 | UNIX64_CREAD | UNIX64_B38400,
	.lflag = UNIX64_ISIG | UNIX64_ICANON | UNIX64_ECHO | UNIX64_ECHOE | UNIX64_ECHOK |
		UNIX64_ECHOCTL | UNIX64_IEXTEN,
	.cc = {
		[UNIX64_VINTR] = 3, [UNIX64_VQUIT] = 28, [UNIX64_VERASE] = 127,
		[UNIX64_VKILL] = 21, [UNIX64_VEOF] = 4, [UNIX64_VMIN] = 1,
		[UNIX64_VSTART] = 17, [UNIX64_VSTOP] = 19, [UNIX64_VSUSP] = 26,
	},
};

static int64_t tty_read64(struct UNIX_FILE64 *file, void *buffer, size_t size);
static int64_t tty_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size);
static int tty_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info);
static void tty_release64(struct UNIX_FILE64 *file);
static int tty_poll64(const struct UNIX_FILE64 *file);
const struct PROCESS_FILE_OPS64 tty_ops64 = {
	.read = tty_read64,
	.write = tty_write64,
	.stat = tty_stat64,
	.release = tty_release64,
	.poll = tty_poll64,
};

struct TTY64 *tty64_create(uint32_t session, uint32_t foreground)
{
	uint64_t irq = platform_irq_save64();
	struct TTY64 *tty = NULL;

	for (size_t i = 0; i < TTY64_MAX && tty == NULL; i++) {
		if (ttys64[i].references == 0) { tty = &ttys64[i]; }
	}
	if (tty != NULL) {
		uint8_t *output = tty->output;

		memset(tty, 0, sizeof(*tty));
		tty->output = output;
		tty->references = 1;
		tty->termios = defaults64;
		tty->session = session;
		tty->foreground = foreground;
	}
	platform_irq_restore64(irq);
	return tty;
}

void tty64_put(struct TTY64 *tty)
{
	uint64_t irq = platform_irq_save64();

	tty->references--;
	platform_irq_restore64(irq);
}

/* Caller holds irq-save. */
static struct TTY64 *session_tty64(uint32_t session)
{
	for (size_t i = 0; i < TTY64_MAX; i++) {
		if (ttys64[i].references != 0 && ttys64[i].session == session) { return &ttys64[i]; }
	}
	return NULL;
}

struct TTY64 *tty64_controlling(void)
{
	uint64_t irq = platform_irq_save64();
	struct TTY64 *tty = session_tty64(process64_current()->sid);

	if (tty != NULL) { tty->references++; }
	platform_irq_restore64(irq);
	return tty;
}

struct TTY64 *tty64_pseudo(uint32_t number)
{
	uint64_t irq = platform_irq_save64();
	struct TTY64 *tty = number < TTY64_MAX ? &ttys64[number] : NULL;

	if (tty != NULL && (tty->references == 0 || !tty->pseudo || tty->hung)) { tty = NULL; }
	if (tty != NULL) { tty->references++; }
	platform_irq_restore64(irq);
	return tty;
}

uint32_t tty64_number(const struct TTY64 *tty) { return (uint32_t) (tty - ttys64); }

void tty64_stream(struct UNIX_FILE64 *file, struct TTY64 *tty)
{
	uint64_t irq = platform_irq_save64();

	file->ops = &tty_ops64;
	file->tty = tty;
	tty->streams++;
	tty->opened = 1;
	platform_irq_restore64(irq);
}

int tty64_try_lock(struct TTY64 *tty)
{
	uint64_t irq = platform_irq_save64();
	int locked = !tty->busy &&
		(tty->console == NULL || console64_tty_lease(tty->console));

	if (locked) {
		tty->busy = 1;
		tty->leased = tty->console;
		tty->references++;
	}
	platform_irq_restore64(irq);
	return locked;
}

void tty64_unlock(struct TTY64 *tty)
{
	for (;;) {
		uint64_t irq = platform_irq_save64();
		uint16_t key;

		/* A key that comes after this look finds the terminal free. */
		if (tty->console == NULL || !console64_tty_next_key(tty->console, &key)) {
			if (tty->leased != NULL) { console64_tty_release(tty->leased); }
			tty->leased = NULL;
			tty->busy = 0;
			process64_wake_on64(&tty->busy);
			tty64_put(tty);
			platform_irq_restore64(irq);
			return;
		}
		platform_irq_restore64(irq);
		console64_tty_key(tty->leased, tty, key);
	}
}

/* OPOST and on to the front end. The caller owns the output. */
static void emit64(struct TTY64 *tty, const char *bytes, size_t size)
{
	char out[2 * TTY64_CHUNK];
	size_t length = 0;
	int newlines = (tty->termios.oflag & UNIX64_OPOST) && (tty->termios.oflag & UNIX64_ONLCR);

	for (size_t i = 0; i < size; i++) {
		if (bytes[i] == '\n' && newlines) { out[length++] = '\r'; }
		out[length++] = bytes[i];
	}
	if (tty->leased != NULL) { console64_tty_write(tty->leased, tty, out, length); }
	else if (tty->pseudo) { pty64_output(tty, out, length); }
}

static void echo64(struct TTY64 *tty, uint8_t byte)
{
	char text[2] = {'^', (char) (byte ^ 0x40)};

	if ((tty->termios.lflag & UNIX64_ECHOCTL) && byte != '\n' && byte != '\t' &&
		(byte < 0x20 || byte == 0x7f)) {
		emit64(tty, text, 2);
		return;
	}
	/* One cell, so that erasing it needs no column. */
	text[0] = byte == '\t' && (tty->termios.lflag & UNIX64_ICANON) ? ' ' : (char) byte;
	emit64(tty, text, 1);
}

/* Remove the last character of the unfinished line. */
static int erase64(struct TTY64 *tty)
{
	char text[4];
	int length = 0, cells = 1;
	uint32_t unicode;
	size_t used;

	while (tty->count > tty->ready && length < 4) {
		uint16_t entry = tty->input[(tty->head + tty->count - 1) % TTY64_INPUT];

		tty->count--;
		length++;
		text[4 - length] = (char) entry;
		if (!(tty->termios.iflag & UNIX64_IUTF8) || (entry & 0xc0) != 0x80) { break; }
	}
	if (length == 0) { return 0; }
	(void) utf8_decode64(text + 4 - length, (size_t) length, &unicode, &used);
	if (length == 1 && ((uint8_t) text[3] < 0x20 || text[3] == 0x7f) && text[3] != '\t') {
		cells = tty->termios.lflag & UNIX64_ECHOCTL ? 2 : 0;
	} else if (utf8_wide64(unicode)) {
		cells = 2;
	}
	if ((tty->termios.lflag & (UNIX64_ECHO | UNIX64_ECHOE)) == (UNIX64_ECHO | UNIX64_ECHOE)) {
		emit64(tty, "\b\b", (size_t) cells);
		emit64(tty, "  ", (size_t) cells);
		emit64(tty, "\b\b", (size_t) cells);
	}
	return 1;
}

static void flush_input64(struct TTY64 *tty)
{
	uint64_t irq = platform_irq_save64();

	tty->head = tty->count = tty->ready = 0;
	process64_wake_on64(&tty->head);
	platform_irq_restore64(irq);
}

static void set_flow64(struct TTY64 *tty, int stopped)
{
	uint64_t irq = platform_irq_save64();

	tty->flow_stopped = stopped;
	if (!stopped) { process64_wake_on64(&tty->busy); }
	platform_irq_restore64(irq);
}

/* A line end always fits; other input leaves room for it. */
static int store64(struct TTY64 *tty, uint16_t entry, int line_end)
{
	uint64_t irq = platform_irq_save64();
	int stored = !tty->hung && tty->count < TTY64_INPUT - (line_end ? 0U : 1U);

	if (stored) {
		tty->input[(tty->head + tty->count++) % TTY64_INPUT] = entry;
		if (line_end || !(tty->termios.lflag & UNIX64_ICANON)) {
			tty->ready = tty->count;
			tty->last_input = unix_ticks64();
			process64_wake_on64(&tty->ready);
		}
	}
	platform_irq_restore64(irq);
	return stored;
}

static int is64(const struct TTY64 *tty, uint8_t byte, unsigned int index)
{
	return byte != 0 && tty->termios.cc[index] == byte;
}

static void input_byte64(struct TTY64 *tty, uint8_t byte)
{
	uint32_t iflag = tty->termios.iflag, lflag = tty->termios.lflag;
	unsigned int number = 0;

	if (iflag & UNIX64_IXON) {
		if (is64(tty, byte, UNIX64_VSTOP)) { set_flow64(tty, 1); return; }
		if (tty->flow_stopped && (iflag & UNIX64_IXANY)) { set_flow64(tty, 0); }
		if (is64(tty, byte, UNIX64_VSTART)) { set_flow64(tty, 0); return; }
	}
	if (lflag & UNIX64_ISIG) {
		number = is64(tty, byte, UNIX64_VINTR) ? UNIX64_SIGINT :
			is64(tty, byte, UNIX64_VQUIT) ? UNIX64_SIGQUIT :
			is64(tty, byte, UNIX64_VSUSP) ? UNIX64_SIGTSTP : 0;
	}
	if (number != 0) {
		if (!(lflag & UNIX64_NOFLSH)) { flush_input64(tty); }
		set_flow64(tty, 0);
		if (lflag & UNIX64_ECHO) { echo64(tty, byte); }
		if (tty->foreground != 0) { (void) signal64_send_group(tty->foreground, number); }
		return;
	}
	if (byte == '\r') {
		if (iflag & UNIX64_IGNCR) { return; }
		if (iflag & UNIX64_ICRNL) { byte = '\n'; }
	} else if (byte == '\n' && (iflag & UNIX64_INLCR)) {
		byte = '\r';
	}
	if (lflag & UNIX64_ICANON) {
		if (is64(tty, byte, UNIX64_VERASE)) { (void) erase64(tty); return; }
		if (is64(tty, byte, UNIX64_VKILL)) {
			while (erase64(tty)) { }
			return;
		}
		if (is64(tty, byte, UNIX64_VEOF)) { (void) store64(tty, TTY_END64, 1); return; }
		if (byte == '\n' || is64(tty, byte, UNIX64_VEOL)) {
			if (store64(tty, byte, 1) && ((lflag & UNIX64_ECHO) ||
				(byte == '\n' && (lflag & UNIX64_ECHONL)))) { echo64(tty, byte); }
			return;
		}
	}
	if (store64(tty, byte, 0) && (lflag & UNIX64_ECHO)) { echo64(tty, byte); }
}

void tty64_input(struct TTY64 *tty, const char *bytes, size_t size)
{
	for (size_t i = 0; i < size; i++) { input_byte64(tty, (uint8_t) bytes[i]); }
}

int tty64_input_full(const struct TTY64 *tty)
{
	return tty->ready > 0 && tty->count >= TTY64_INPUT - 1;
}

void tty64_hangup(struct TTY64 *tty)
{
	uint64_t irq = platform_irq_save64();
	uint32_t groups[2] = {tty->session, tty->foreground};

	if (!tty->hung) {
		tty->hung = 1;
		tty->session = tty->foreground = 0;
		flush_input64(tty);
		set_flow64(tty, 0);
		/* A leader's group carries the session's number. */
		for (size_t i = 0; i < 2; i++) {
			if (groups[i] == 0 || (i == 1 && groups[1] == groups[0])) { continue; }
			(void) signal64_send_group(groups[i], UNIX64_SIGHUP);
			(void) signal64_send_group(groups[i], UNIX64_SIGCONT);
		}
		process64_wake_on64(&tty->ready);
		process64_wake_on64(&tty->out_head);
	}
	platform_irq_restore64(irq);
}

/* Give up the session. Caller holds irq-save. */
static void leave64(struct TTY64 *tty)
{
	uint32_t group = tty->foreground;

	tty->session = tty->foreground = 0;
	(void) signal64_send_group(group, UNIX64_SIGHUP);
	(void) signal64_send_group(group, UNIX64_SIGCONT);
}

void tty64_session_end(const struct PROCESS64 *leader)
{
	struct TTY64 *tty = leader->pid == leader->sid ? session_tty64(leader->sid) : NULL;

	if (tty != NULL && tty->pseudo) { leave64(tty); }
}

void tty64_resize(struct TTY64 *tty, uint32_t rows, uint32_t columns)
{
	uint64_t irq = platform_irq_save64();

	if (tty->rows != rows || tty->columns != columns) {
		tty->rows = (uint16_t) rows;
		tty->columns = (uint16_t) columns;
		if (tty->foreground != 0) {
			(void) signal64_send_group(tty->foreground, UNIX64_SIGWINCH);
		}
	}
	platform_irq_restore64(irq);
}

/* Caller holds irq-save. Whether a process of this session may go on with what
 * only the foreground may do; else errno, and its group has been signalled.
 */
static int foreground64(const struct TTY64 *tty, unsigned int number)
{
	struct PROCESS64 *process = process64_current();

	return tty->session != process->sid || tty->foreground == process->pgid ? 0 :
		signal64_background(process, number);
}

/* Move what one read may have. Caller holds irq-save. */
static size_t take64(struct TTY64 *tty, uint8_t *buffer, size_t size)
{
	int lines = (tty->termios.lflag & UNIX64_ICANON) != 0;
	size_t done = 0;

	while (tty->ready > 0) {
		uint16_t entry = tty->input[tty->head];

		/* An EOF right after the data ends this read, not the next. */
		if (done == size && !(lines && entry == TTY_END64)) { break; }
		tty->head = (tty->head + 1) % TTY64_INPUT;
		tty->ready--;
		tty->count--;
		if (entry == TTY_END64) {
			if (lines) { break; }
			continue;
		}
		buffer[done++] = (uint8_t) entry;
		if (lines && (entry == '\n' || is64(tty, (uint8_t) entry, UNIX64_VEOL))) { break; }
	}
	process64_wake_on64(&tty->head);
	return done;
}

/* Raw reads: whether VMIN and VTIME let one end now, else how long it may
 * still sleep in *wait, 0 for no limit. Caller holds irq-save.
 */
static int raw_ready64(const struct TTY64 *tty, size_t size, uint64_t start, uint64_t *wait)
{
	uint32_t minimum = tty->termios.cc[UNIX64_VMIN];
	/* Tenths of a second in ticks; one more never cuts a tenth short. */
	uint64_t limit = tty->termios.cc[UNIX64_VTIME] * 10U + 1U;
	uint64_t elapsed = unix_ticks64() - start;

	/* VTIME runs between bytes with VMIN, else from the start of the read. */
	if (minimum != 0 && unix_ticks64() - tty->last_input < elapsed) {
		elapsed = unix_ticks64() - tty->last_input;
	}
	*wait = 0;
	if (tty->ready > 0 && (tty->ready >= minimum || tty->ready >= size)) { return 1; }
	if (tty->termios.cc[UNIX64_VTIME] == 0) { return minimum == 0; }
	if (minimum != 0 && tty->ready == 0) { return 0; }
	if (elapsed >= limit) { return 1; }
	*wait = limit - elapsed;
	return 0;
}

static int64_t tty_read64(struct UNIX_FILE64 *file, void *buffer, size_t size)
{
	struct TTY64 *tty = file->tty;
	uint64_t start = unix_ticks64();

	for (;;) {
		uint64_t irq = platform_irq_save64(), wait = 0;
		int64_t result = tty->hung ? 0 : foreground64(tty, UNIX64_SIGTTIN);
		int done = result != 0 || tty->hung;

		if (!done && (tty->termios.lflag & UNIX64_ICANON ? tty->ready > 0 :
			raw_ready64(tty, size, start, &wait))) {
			result = (int64_t) take64(tty, buffer, size);
			done = 1;
		}
		if (!done) {
			result = file->flags & PROCESS_FILE_NONBLOCK64 ? -11 :
				process64_wait_time64(&tty->ready, wait);
			done = result != 0;
		}
		platform_irq_restore64(irq);
		if (done) { return result; }
	}
}

static int64_t tty_write64(struct UNIX_FILE64 *file, const void *buffer, size_t size)
{
	struct TTY64 *tty = file->tty;
	size_t done = 0;

	while (done < size) {
		uint64_t irq = platform_irq_save64();
		size_t chunk = size - done < TTY64_CHUNK ? size - done : TTY64_CHUNK;
		int status = tty->hung ? -5 : tty->termios.lflag & UNIX64_TOSTOP ?
			foreground64(tty, UNIX64_SIGTTOU) : 0, locked = 0, room = pty64_room(tty);

		if (status == 0 && (tty->flow_stopped || !room) &&
			(file->flags & PROCESS_FILE_NONBLOCK64)) {
			status = -11;
		}
		if (status == 0) {
			locked = !tty->flow_stopped && room && tty64_try_lock(tty);
			if (!locked) {
				status = process64_wait_on64(room ? (const void *) &tty->busy : &tty->out_head);
			}
		}
		platform_irq_restore64(irq);
		if (status != 0) { return done != 0 ? (int64_t) done : status; }
		if (!locked) { continue; }
		emit64(tty, (const char *) buffer + done, chunk);
		tty64_unlock(tty);
		done += chunk;
	}
	return (int64_t) done;
}

static int tty_stat64(struct UNIX_FILE64 *file, struct FILE_INFO64 *info)
{
	*info = (struct FILE_INFO64) {
		.identity64 = file->node != NULL ? file->node->identity : VFS_TTY_IDENTITY64,
		.flags64 = FILE_DEVICE64,
	};
	return 0;
}

static void tty_release64(struct UNIX_FILE64 *file)
{
	if (--file->tty->streams == 0) { process64_wake_on64(&file->tty->out_count); }
	tty64_put(file->tty);
}

/* Whether a read would find something; VMIN counts when nothing times out. */
static int tty_poll64(const struct UNIX_FILE64 *file)
{
	const struct TTY64 *tty = file->tty;
	const uint8_t *cc = tty->termios.cc;
	uint32_t minimum = !(tty->termios.lflag & UNIX64_ICANON) && cc[UNIX64_VTIME] == 0 &&
		cc[UNIX64_VMIN] != 0 ? cc[UNIX64_VMIN] : 1;

	if (tty->hung) { return UNIX64_POLLIN | UNIX64_POLLHUP; }
	return (tty->ready >= minimum ? UNIX64_POLLIN : 0) |
		(tty->flow_stopped || !pty64_room(tty) ? 0 : UNIX64_POLLOUT);
}

static void set_termios64(struct TTY64 *tty, const struct UNIX_TERMIOS64 *wire)
{
	uint64_t irq = platform_irq_save64();
	uint32_t old = tty->termios.lflag;

	/* What is not supported reads back as off. */
	tty->termios.iflag = wire->iflag & IFLAGS64;
	tty->termios.oflag = wire->oflag & OFLAGS64;
	tty->termios.lflag = wire->lflag & LFLAGS64;
	tty->termios.cflag = UNIX64_CS8 | UNIX64_CREAD | (wire->cflag & UNIX64_CBAUD);
	memcpy(tty->termios.cc, wire->cc, sizeof(tty->termios.cc));
	/* The line being edited becomes readable as it is. */
	if ((old & UNIX64_ICANON) && !(tty->termios.lflag & UNIX64_ICANON)) {
		tty->ready = tty->count;
	}
	if (!(tty->termios.iflag & UNIX64_IXON)) { set_flow64(tty, 0); }
	process64_wake_on64(&tty->ready);
	platform_irq_restore64(irq);
}

/* Operations that change the terminal for everybody. */
static int64_t change64(struct TTY64 *tty, uint64_t operation, uint64_t argument,
	uint64_t when)
{
	struct UNIX_TERMIOS64 termios;
	struct UNIX_WINSIZE64 size;
	uint64_t irq;
	int64_t status = 0;

	if (operation == UNIX64_TTY_SETATTR) {
		if (when > UNIX64_TCSAFLUSH) { return -22; }
		status = copy_from_user64(&termios, (const void *) argument, sizeof(termios));
	} else if (operation == UNIX64_TTY_SETSIZE) {
		status = copy_from_user64(&size, (const void *) argument, sizeof(size));
	} else if (operation == UNIX64_TTY_SETPGRP) {
		if (tty->session != process64_current()->sid) { return -25; }
	} else if (argument > (operation == UNIX64_TTY_FLOW ? UNIX64_TCION : UNIX64_TCIOFLUSH)) {
		return -22;
	}
	if (status != 0) { return status; }
	irq = platform_irq_save64();
	status = foreground64(tty, UNIX64_SIGTTOU);
	if (status == 0 && operation == UNIX64_TTY_SETPGRP) {
		status = job64_check_group(argument, tty->session);
		if (status == 0) { tty->foreground = (uint32_t) argument; }
	}
	platform_irq_restore64(irq);
	if (status != 0) { return status; }
	/* Output reaches the screen inside write, so there is none to drain. */
	switch (operation) {
	case UNIX64_TTY_SETATTR:
		if (when == UNIX64_TCSAFLUSH) { flush_input64(tty); }
		set_termios64(tty, &termios);
		break;
	case UNIX64_TTY_SETSIZE: tty64_resize(tty, size.rows, size.columns); break;
	case UNIX64_TTY_FLUSH:
		if (argument != UNIX64_TCOFLUSH) { flush_input64(tty); }
		break;
	case UNIX64_TTY_FLOW:
		if (argument <= UNIX64_TCOON) { set_flow64(tty, argument == UNIX64_TCOOFF); }
		break;
	}
	return 0;
}

/* Only a session leader takes or leaves a terminal for its session. */
static int64_t control_session64(struct TTY64 *tty, int take)
{
	const struct PROCESS64 *process = process64_current();
	uint64_t irq = platform_irq_save64();
	int64_t status = process->pid == process->sid ? 0 : -1;

	if (!take) {
		if (tty->session != process->sid) { status = -25; }
		if (status == 0) { leave64(tty); }
	} else if (tty->hung) {
		status = -5;
	} else if (status == 0 && tty->session != process->sid) {
		if (tty->session != 0 || session_tty64(process->sid) != NULL) { status = -1; }
		else {
			tty->session = process->sid;
			tty->foreground = process->pgid;
		}
	}
	platform_irq_restore64(irq);
	return status;
}

int64_t tty64_control(const struct PROCESS64_FILE *file, uint64_t operation,
	uint64_t argument, uint64_t when)
{
	struct TTY64 *tty = process_file_terminal64(file);
	struct UNIX_TERMIOS64 termios;
	struct UNIX_WINSIZE64 size;

	if (tty == NULL) { return -25; }
	if (operation == UNIX64_TTY_NUMBER) { return tty->pseudo ? (int64_t) tty64_number(tty) : -25; }
	if (tty->hung) { return -5; }
	switch (operation) {
	case UNIX64_TTY_GETATTR:
		termios = tty->termios;
		return copy_to_user64((void *) argument, &termios, sizeof(termios));
	case UNIX64_TTY_GETSIZE:
		size = (struct UNIX_WINSIZE64) {.rows = tty->rows, .columns = tty->columns};
		return copy_to_user64((void *) argument, &size, sizeof(size));
	case UNIX64_TTY_GETPGRP:
	case UNIX64_TTY_GETSID:
		if (tty->session != process64_current()->sid && file->shared->ops != &pty_ops64) {
			return -25;
		}
		return operation == UNIX64_TTY_GETSID ? tty->session : tty->foreground;
	case UNIX64_TTY_SETATTR:
	case UNIX64_TTY_SETSIZE:
	case UNIX64_TTY_SETPGRP:
	case UNIX64_TTY_FLUSH:
	case UNIX64_TTY_FLOW:
	case UNIX64_TTY_DRAIN:
		return change64(tty, operation, argument, when);
	case UNIX64_TTY_CONTROL_SET:
	case UNIX64_TTY_CONTROL_LEAVE:
		return control_session64(tty, operation == UNIX64_TTY_CONTROL_SET);
	default: return -22;
	}
}
