/* Terminal and its console front end: line discipline, job control, keys and
 * Hangul composition, over a text screen instead of pixels.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src64/kernel/tty64.c"
#include "../src64/kernel/pty64.c"
#include "../src64/kernel/console_tty64.c"
#include "../src64/kernel/console_escape64.c"

#define COLUMNS64 40
#define ROWS64 8

static struct CONSOLE64 con64;
static struct PROCESS64 process64 = {.pid = 7, .sid = 7, .pgid = 7};
static uint64_t now64;
static int irq64, leases64, shown64, hidden64, sent64[8], sends64, background64;
static char screen64[ROWS64][COLUMNS64 * 4 + 1];
/* Colors of each cell, foreground in the high digit. */
static uint8_t colors_seen64[ROWS64][COLUMNS64];
static void (*sleeper64)(void);
static const void *sleeping64;
static uint8_t *backing64;
struct MEMMAN64 memman64;

void vfs_attr_new64(struct VFS_ATTR64 *attr, const struct VFS_ATTR64 *dir, uint32_t mode)
{
	assert(dir->mode == 0);
	*attr = (struct VFS_ATTR64) {.mode = mode, .uid = 9};
}

uintptr_t memman64_alloc_4k(struct MEMMAN64 *man, size_t size)
{
	assert(man == &memman64 && size == PTY64_OUTPUT);
	return (uintptr_t) backing64;
}

uint64_t platform_irq_save64(void) { uint64_t old = (uint64_t) irq64; irq64 = 1; return old; }
void platform_irq_restore64(uint64_t value) { irq64 = (int) value; }
void platform_irq_disable64(void) { irq64 = 1; }
void platform_irq_enable64(void) { irq64 = 0; }
struct PROCESS64 *process64_current(void) { return &process64; }
struct TASK64 *task_now64(void) { return NULL; }
int task_run64(struct TASK64 *task, int level, int priority)
{
	(void) task; (void) level; (void) priority;
	return 0;
}
int task_sleep64(struct TASK64 *task) { (void) task; return 0; }
struct CONSOLE64 *console_self64(void) { return &con64; }
int console64_close_requested(const struct CONSOLE64 *con) { return con->close_requested; }
void console64_process_input_key(struct CONSOLE64 *con, uint16_t key) { (void) con; (void) key; }
uint64_t unix_ticks64(void) { return now64; }
void console_serial64(char c) { (void) c; }
const uint8_t *console64_hangul_font(void) { return (const uint8_t *) screen64; }
void console_cursor_wait64(struct CONSOLE64 *con, int waiting) { con->caret_wanted = waiting; }
void console_cursor_activity64(struct CONSOLE64 *con) { (void) con; }
void console_toggle_language64(struct CONSOLE64 *con) { con->lang_hangul ^= 1; }
void console64_set_raw_con(struct CONSOLE64 *con, int on) { con->raw_mode = on; }
void console_overlay_show64(struct CONSOLE64 *con)
{
	if (!con->overlay_drawn) { con->overlay_drawn = 1; shown64++; }
}
void console_overlay_hide64(struct CONSOLE64 *con)
{
	if (con->overlay_drawn) { con->overlay_drawn = 0; hidden64++; }
}
int console64_tty_lease(struct CONSOLE64 *con) { (void) con; leases64++; return 1; }
void console64_tty_release(struct CONSOLE64 *con) { (void) con; leases64--; }
int copy_from_user64(void *out, const void *in, size_t size) { memcpy(out, in, size); return 0; }
int copy_to_user64(void *out, const void *in, size_t size) { memcpy(out, in, size); return 0; }

struct TTY64 *process_file_terminal64(const struct PROCESS64_FILE *file)
{
	return file->shared->ops == &tty_ops64 || file->shared->ops == &pty_ops64 ?
		file->shared->tty : NULL;
}
int signal64_send_group(uint32_t pgid, unsigned int number)
{
	assert(pgid != 0 && sends64 < 8);
	sent64[sends64++] = (int) (pgid * 100 + number);
	return 0;
}
int signal64_background(const struct PROCESS64 *process, unsigned int number)
{
	assert(irq64 && process == &process64);
	return background64 != 0 ? background64 : -(int) number;
}
int job64_check_group(uint64_t pgid, uint32_t sid)
{
	assert(irq64 && sid == process64.sid);
	return pgid == 9 ? 0 : -1;
}
void process64_wake_on64(const void *channel)
{
	if (channel == sleeping64) { sleeping64 = NULL; }
}
int process64_wait_on64(const void *channel) { return process64_wait_time64(channel, 0); }
int process64_wait_time64(const void *channel, uint64_t ticks)
{
	void (*run)(void) = sleeper64;

	assert(irq64 && channel != NULL);
	now64 += ticks;
	if (run == NULL) { return ticks != 0 ? 0 : -4; }
	sleeper64 = NULL;
	sleeping64 = channel;
	irq64 = 0;
	run();
	irq64 = 1;
	assert(sleeping64 == NULL);
	return 0;
}

/* A row holds one byte a cell; the second cell of a wide one is '_'. */
void console_put_char64(struct CONSOLE64 *con, const char *text, int length)
{
	uint32_t unicode;
	size_t used;
	int column = con->cursor_x / 8;

	assert(leases64 == 1 && !con->overlay_drawn);
	assert(utf8_decode64(text, (size_t) length, &unicode, &used) == 0 || length == 1);
	screen64[con->cursor_y / 16][column] = length == 1 ? text[0] : 'H';
	if (utf8_wide64(unicode)) { screen64[con->cursor_y / 16][column + 1] = '_'; }
	colors_seen64[con->cursor_y / 16][column] = (uint8_t) (con->color_fg << 4 | con->color_bg);
	con->cursor_x += utf8_wide64(unicode) ? 16 : 8;
	assert(con->cursor_x <= con->width);
}
void console_newline64(struct CONSOLE64 *con)
{
	con->cursor_x = 0;
	con->cursor_y += 16;
	assert(con->cursor_y < ROWS64 * 16);
}

void console_clear_screen64(struct CONSOLE64 *con)
{
	memset(screen64, 0, sizeof(screen64));
	con->cursor_x = con->cursor_y = 0;
}
void console_clear_cells64(struct CONSOLE64 *con, uint32_t row, uint32_t col,
	uint32_t rows, uint32_t cols)
{
	for (uint32_t y = row; y < ROWS64 && y - row < rows; y++) {
		for (uint32_t x = col; x < COLUMNS64 && x - col < cols; x++) {
			screen64[y][x] = '.';
			colors_seen64[y][x] = con->color_bg;
		}
	}
}

static void clear64(void)
{
	memset(screen64, 0, sizeof(screen64));
	con64.cursor_x = con64.cursor_y = 0;
}

static void type64(const char *text)
{
	assert(tty64_try_lock(con64.tty));
	tty64_input(con64.tty, text, strlen(text));
	tty64_unlock(con64.tty);
	assert(leases64 == 0 && !con64.tty->busy && irq64 == 0);
}

static struct UNIX_FILE64 file64 = {.ops = &tty_ops64};

static void expect64(size_t size, const char *text)
{
	char buffer[2 * TTY64_INPUT] = {0};
	int64_t count = file64.ops->read(&file64, buffer, size);

	if (count != (int64_t) strlen(text) || memcmp(buffer, text, strlen(text)) != 0) {
		fprintf(stderr, "read %lld %s, want %s\n", (long long) count, buffer, text);
		assert(0);
	}
}

static int64_t read64(size_t size)
{
	char buffer[64];

	return file64.ops->read(&file64, buffer, size);
}

static int64_t control64(uint64_t operation, uintptr_t argument)
{
	struct PROCESS64_FILE file = {.used = 1, .shared = &file64};

	return tty64_control(&file, operation, argument, 0);
}

static void mode64(uint32_t off, uint32_t on, uint8_t minimum, uint8_t time)
{
	struct UNIX_TERMIOS64 termios;

	assert(control64(UNIX64_TTY_GETATTR, (uintptr_t) &termios) == 0);
	termios.lflag = (termios.lflag & ~off) | on;
	termios.cc[UNIX64_VMIN] = minimum;
	termios.cc[UNIX64_VTIME] = time;
	assert(control64(UNIX64_TTY_SETATTR, (uintptr_t) &termios) == 0);
}

static void late_line64(void) { type64("late\n"); }
static void one_byte64(void) { type64("a"); }
static void slow_byte64(void) { now64 += 100; type64("b"); }

static void lines64(void)
{
	char bulk[TTY64_INPUT + 8];

	clear64();
	type64("ab\177c");
	assert(read64(8) == -4 && strcmp(screen64[0], "ac") == 0);
	type64("\r");
	assert(con64.cursor_x == 0 && con64.cursor_y == 16);
	expect64(8, "ac\n");
	/* A Hangul syllable is one character of two cells, a control two. */
	clear64();
	type64("x가\177y\003");
	assert(strcmp(screen64[0], "xy^C") == 0 && sends64 == 1 && sent64[0] == 702);
	assert(read64(8) == -4);
	clear64();
	type64("q\001\177\177z\025w\n");
	assert(strcmp(screen64[0], "w  ") == 0);
	expect64(8, "w\n");
	assert(tty_poll64(&file64) == UNIX64_POLLOUT);
	type64("abc");
	assert(tty_poll64(&file64) == UNIX64_POLLOUT);
	type64("\n");
	assert(tty_poll64(&file64) == (UNIX64_POLLIN | UNIX64_POLLOUT));
	con64.tty->flow_stopped = 1;
	assert(tty_poll64(&file64) == UNIX64_POLLIN);
	con64.tty->flow_stopped = 0;
	expect64(8, "abc\n");
	/* EOF ends a line without a byte, and only one read. */
	type64("abc\004\004de\nf\n");
	expect64(3, "abc");
	assert(read64(8) == 0);
	expect64(2, "de");
	expect64(8, "\n");
	expect64(8, "f\n");
	sleeper64 = late_line64;
	expect64(8, "late\n");
	/* A full line can still be ended. */
	memset(bulk, 'b', sizeof(bulk));
	bulk[TTY64_INPUT + 6] = '\n'; bulk[TTY64_INPUT + 7] = '\0';
	mode64(UNIX64_ECHO, 0, 1, 0);
	type64(bulk);
	bulk[TTY64_INPUT - 1] = '\n'; bulk[TTY64_INPUT] = '\0';
	expect64(sizeof(bulk), bulk);
	/* Without echo only the wanted newline shows. */
	clear64();
	mode64(0, UNIX64_ECHONL, 1, 0);
	type64("pw\n");
	assert(screen64[0][0] == 0 && con64.cursor_y == 16);
	expect64(8, "pw\n");
	mode64(UNIX64_ECHONL, UNIX64_ECHO, 1, 0);
	/* Leaving canonical mode hands over what was typed. */
	type64("half");
	mode64(UNIX64_ICANON, 0, 1, 0);
	expect64(8, "half");
	mode64(0, UNIX64_ICANON, 1, 0);
}

static void raw64(void)
{
	uint64_t start;

	mode64(UNIX64_ICANON | UNIX64_ECHO, 0, 3, 0);
	type64("ab");
	assert(read64(8) == -4);
	sleeper64 = one_byte64;
	expect64(8, "aba");
	type64("ab");
	expect64(2, "ab");
	mode64(0, 0, 0, 0);
	assert(read64(8) == 0);
	type64("ab\n");
	expect64(1, "a");
	expect64(8, "b\n");
	/* VTIME alone limits the whole read; 5 tenths are at least 50 ticks. */
	mode64(0, 0, 0, 5);
	start = now64;
	assert(read64(8) == 0 && now64 - start >= 50 && now64 - start <= 52);
	sleeper64 = one_byte64;
	expect64(8, "a");
	/* With VMIN it runs between bytes, and never before the first. */
	mode64(0, 0, 3, 5);
	assert(read64(8) == -4);
	type64("a");
	now64 += 1000;
	start = now64;
	expect64(8, "a");
	assert(now64 - start >= 50 && now64 - start <= 52);
	sleeper64 = slow_byte64;
	start = now64;
	expect64(8, "b");
	assert(now64 - start >= 150 && now64 - start <= 152);
	mode64(0, 0, 2, 0);
	type64("a");
	assert(tty_poll64(&file64) == UNIX64_POLLOUT);
	mode64(0, 0, 2, 1);
	assert(tty_poll64(&file64) & UNIX64_POLLIN);
	mode64(0, 0, 0, 0);
	assert(tty_poll64(&file64) & UNIX64_POLLIN);
	expect64(8, "a");
	assert(tty_poll64(&file64) == UNIX64_POLLOUT);
	file64.flags |= PROCESS_FILE_NONBLOCK64;
	mode64(0, 0, 1, 0);
	assert(read64(8) == -11);
	file64.flags = 0;
	/* No signals without ISIG. */
	sends64 = 0;
	mode64(UNIX64_ISIG, 0, 1, 0);
	type64("\003\032");
	expect64(8, "\003\032");
	assert(sends64 == 0);
	mode64(0, UNIX64_ISIG | UNIX64_ICANON | UNIX64_ECHO, 1, 0);
}

static void resume64(void) { type64("\021"); }

static void output64(void)
{
	struct UNIX_TERMIOS64 termios;

	clear64();
	assert(file64.ops->write(&file64, "ab\ncd\tz\b\by", 10) == 10);
	assert(strcmp(screen64[0], "ab") == 0 && strcmp(screen64[1], "cd") == 0);
	assert(screen64[1][8] == 'z' && screen64[1][7] == 'y');
	/* A syllable split between writes is still one. */
	clear64();
	assert(file64.ops->write(&file64, "\xea\xb0", 2) == 2 && con64.cursor_x == 0);
	assert(file64.ops->write(&file64, "\x80!", 2) == 2);
	assert(strcmp(screen64[0], "H_!") == 0);
	assert(file64.ops->write(&file64, "\xea" "a", 2) == 2 && screen64[0][4] == 'a');
	/* Without OPOST a newline only moves down. */
	assert(control64(UNIX64_TTY_GETATTR, (uintptr_t) &termios) == 0);
	termios.oflag = 0;
	assert(control64(UNIX64_TTY_SETATTR, (uintptr_t) &termios) == 0);
	assert(file64.ops->write(&file64, "\nb", 2) == 2 && screen64[1][5] == 'b');
	termios.oflag = UNIX64_OPOST | UNIX64_ONLCR; termios.iflag |= 1;
	assert(control64(UNIX64_TTY_SETATTR, (uintptr_t) &termios) == 0);
	assert(control64(UNIX64_TTY_GETATTR, (uintptr_t) &termios) == 0 && !(termios.iflag & 1));
	/* Ctrl-S holds writers until Ctrl-Q. */
	clear64();
	type64("\023");
	assert(file64.ops->write(&file64, "a", 1) == -4);
	file64.flags = PROCESS_FILE_NONBLOCK64;
	assert(file64.ops->write(&file64, "a", 1) == -11);
	file64.flags = 0;
	sleeper64 = resume64;
	assert(file64.ops->write(&file64, "a", 1) == 1 && strcmp(screen64[0], "a") == 0);
	/* The owner takes the keys that came while it held the output. */
	assert(tty64_try_lock(con64.tty) && !tty64_try_lock(con64.tty));
	console64_post_key(&con64, 0x1e);
	assert(con64.tty->count == 0);
	assert(console64_post_input_key(&con64, 0x1c) == 0);
	tty64_unlock(con64.tty);
	expect64(8, "a\n");
}

static void jobs64(void)
{
	struct TTY64 *tty = con64.tty;
	struct UNIX_WINSIZE64 size;
	struct UNIX_TERMIOS64 termios;

	sends64 = 0;
	assert(control64(UNIX64_TTY_GETPGRP, 0) == 7 && control64(UNIX64_TTY_GETSID, 0) == 7);
	assert(control64(UNIX64_TTY_SETPGRP, 8) == -1);
	assert(control64(UNIX64_TTY_SETPGRP, 9) == 0 && tty->foreground == 9);
	type64("\032\034");
	assert(sends64 == 2 && sent64[0] == 920 && sent64[1] == 903);
	/* Now in the background. */
	assert(read64(8) == -UNIX64_SIGTTIN);
	assert(file64.ops->write(&file64, "a", 1) == 1);
	assert(control64(UNIX64_TTY_SETPGRP, 9) == -UNIX64_SIGTTOU);
	assert(control64(UNIX64_TTY_GETATTR, (uintptr_t) &termios) == 0);
	assert(control64(UNIX64_TTY_SETATTR, (uintptr_t) &termios) == -UNIX64_SIGTTOU);
	tty->termios.lflag |= UNIX64_TOSTOP;
	assert(file64.ops->write(&file64, "a", 1) == -UNIX64_SIGTTOU);
	tty->termios.lflag &= ~UNIX64_TOSTOP;
	/* Another session has no job control here. */
	process64.sid = 5;
	assert(control64(UNIX64_TTY_GETPGRP, 0) == -25 && control64(UNIX64_TTY_SETPGRP, 9) == -25);
	assert(tty64_controlling() == NULL);
	assert(control64(UNIX64_TTY_SETATTR, (uintptr_t) &termios) == 0);
	process64.sid = 7;
	assert(tty64_controlling() == tty);
	tty64_put(tty);
	tty->foreground = 7;
	assert(control64(99, 0) == -22 && control64(UNIX64_TTY_FLUSH, 3) == -22);
	type64("gone\n");
	assert(control64(UNIX64_TTY_FLUSH, UNIX64_TCOFLUSH) == 0 && tty->count == 5);
	assert(control64(UNIX64_TTY_FLUSH, 0) == 0 && tty->count == 0);
	sends64 = 0;
	assert(control64(UNIX64_TTY_GETSIZE, (uintptr_t) &size) == 0);
	assert(size.rows == ROWS64 && size.columns == COLUMNS64);
	tty64_resize(tty, ROWS64, COLUMNS64);
	assert(sends64 == 0);
	tty64_resize(tty, 5, COLUMNS64);
	assert(sends64 == 1 && sent64[0] == 728);
}

static void keys64(const char *codes, size_t size)
{
	for (size_t i = 0; i < size; i++) { console64_post_key(&con64, (uint8_t) codes[i]); }
}
#define KEYS64(codes) keys64(codes, sizeof(codes) - 1)

static void hangul64(void)
{
	clear64();
	con64.lang_hangul = 1;
	shown64 = hidden64 = 0;
	/* ㅎ ㅏ ㄴ ㄱ ㅡ ㄹ: only finished syllables reach the program. */
	KEYS64("\x22\x25\x1f");
	assert(con64.tty->count == 0 && screen64[0][0] == 0 && con64.overlay_drawn);
	KEYS64("\x13\x32\x21");
	assert(con64.tty->count == 3 && strcmp(screen64[0], "H_") == 0);
	/* Output of a program slips under the syllable. */
	assert(file64.ops->write(&file64, "!", 1) == 1 && con64.overlay_drawn);
	KEYS64("\x0e\x0e");
	assert(con64.tty->count == 3 && con64.overlay_drawn);
	KEYS64("\x0e");
	assert(!con64.overlay_drawn && shown64 == hidden64);
	KEYS64("\x22\x25\x1c");
	expect64(16, "한하\n");
	/* Ctrl-C and language changes finish it first. */
	sends64 = 0;
	KEYS64("\x22\x1d\x2e\x9d");
	assert(sends64 == 1 && sent64[0] == 702 && con64.tty->count == 0 && !con64.overlay_drawn);
	/* A password shows neither. */
	mode64(UNIX64_ECHO, 0, 1, 0);
	shown64 = 0;
	KEYS64("\x22\x25\x2a\x39\xaa\x1e\x1c");
	assert(shown64 == 0 && !con64.lang_hangul);
	expect64(16, "하a\n");
	/* Raw programs do see the preedit, over their own text. */
	mode64(UNIX64_ICANON, 0, 1, 0);
	con64.lang_hangul = 1;
	KEYS64("\x22");
	assert(shown64 == 1 && con64.tty->count == 0);
	console64_post_key(&con64, KEY64_LEFT);
	expect64(16, "ㅎ\033[D");
	con64.lang_hangul = 0;
	mode64(UNIX64_ISIG, 0, 1, 0);
	KEYS64("\x38\x1e\xb8\x01\x0f\x0e\x1d\x2b\x9d\x1c");
	expect64(16, "\033a\033\t\177\034\n");
	mode64(0, UNIX64_ISIG | UNIX64_ICANON | UNIX64_ECHO, 1, 0);
	console64_post_key(&con64, KEY64_UP);
	assert(con64.tty->count == 0);
}

static void put64(const char *text)
{
	assert(file64.ops->write(&file64, text, strlen(text)) == (int64_t) strlen(text));
}

static int at64(int row, int column)
{
	return con64.cursor_y == row * 16 && con64.cursor_x == column * 8;
}

/* Rows 0 to 2 full of x, and the cursor in the middle one. */
static void fill64(void)
{
	clear64();
	for (int i = 0; i < 3 * COLUMNS64; i++) { put64("x"); }
	put64("\033[2;3H");
}

static void escapes64(void)
{
	clear64();
	put64("\033[4;11Hab\033[A\033[2Bc\033[3Dd\033[2;Ce");
	assert(screen64[3][10] == 'a' && screen64[3][11] == 'b' && screen64[4][12] == 'c');
	assert(screen64[4][10] == 'd' && screen64[4][13] == 'e');
	/* Every move stops at the edge; a missing or zero number is one. */
	put64("\033[99B\033[65537C");
	assert(at64(ROWS64 - 1, COLUMNS64 - 1));
	put64("\033[99A\033[99D\033[B\033[0C");
	assert(at64(1, 1));
	put64("\033[5G\033[3d");
	assert(at64(2, 4));
	put64("\033[;7f");
	assert(at64(0, 6));
	put64("\033[H\ta\033[1;39H\t");
	assert(screen64[0][8] == 'a' && at64(0, COLUMNS64 - 1));
	/* A full row wraps with the next character only. */
	put64("yz");
	assert(screen64[0][COLUMNS64 - 1] == 'y' && screen64[1][0] == 'z' && at64(1, 1));
	put64("\033[1;40Hy\033[D");
	assert(at64(0, COLUMNS64 - 2));
	put64("\033[1;40H가");
	assert(screen64[1][0] == 'H' && at64(1, 2));

	fill64();
	put64("\033[K");
	assert(screen64[1][1] == 'x' && screen64[1][2] == '.' && screen64[1][39] == '.');
	assert(screen64[0][39] == 'x' && screen64[2][0] == 'x' && at64(1, 2));
	fill64();
	put64("\033[1K");
	assert(screen64[1][0] == '.' && screen64[1][2] == '.' && screen64[1][3] == 'x');
	fill64();
	put64("\033[2K");
	assert(strspn(screen64[1], ".") == 40 && screen64[0][0] == 'x' && screen64[2][0] == 'x');
	fill64();
	put64("\033[J");
	assert(screen64[0][39] == 'x' && screen64[1][1] == 'x' && screen64[1][2] == '.');
	assert(screen64[2][0] == '.' && screen64[7][39] == '.');
	fill64();
	put64("\033[1J");
	assert(screen64[0][0] == '.' && screen64[1][2] == '.' && screen64[1][3] == 'x');
	assert(screen64[2][0] == 'x');
	fill64();
	put64("\033[44m\033[2J\033[0m");
	assert(screen64[0][0] == '.' && screen64[2][39] == '.' && colors_seen64[1][1] == 4);
	assert(at64(1, 2));

	/* Colors, and reverse only for text. */
	clear64();
	put64("\033[31;42ma\033[7mb\033[K\033[27mc\033[39md\033[49me\033[90;104mf\033[mg");
	put64("\033[33;38;5;31mh\033[36;48;2;31;32;35mi\033[1;91;100mj\033[0;7mk\033[ml");
	assert(memcmp(colors_seen64[0], "\x12\x21\x12\x72\x70\xf4\x70\x30\x60\x1f\x07\x70", 12) == 0);
	assert(colors_seen64[0][12] == 2);
	/* Reverse stays off the row that a wrap scrolls in. */
	put64("\033[1;40H\033[7mab\033[m");
	assert(colors_seen64[0][39] == 0x07 && colors_seen64[1][0] == 0x07);

	/* Saved position and colors, and a full reset. */
	put64("\033[3;4H\033[31;7m\0337\033[H\033[0m\0338s");
	assert(screen64[2][3] == 's' && colors_seen64[2][3] == 0x01);
	con64.height = 2 * 16;
	put64("\0338");
	assert(at64(1, 3));
	con64.height = ROWS64 * 16;
	put64("\033[?25l");
	assert(!con64.caret_wanted);
	put64("\033[?25h");
	assert(con64.caret_wanted);
	put64("\033[?25l\033cr");
	assert(con64.caret_wanted && screen64[0][0] == 'r' && colors_seen64[0][0] == 0x70);
	assert(screen64[2][3] == 0);

	/* Split anywhere, unknown ones vanish, and text goes on after them. */
	clear64();
	for (const char *text = "\033[3;2H가\033]0;제목\a\033]x\033\\\033(c\033[?1049h\033[>c\033[4 q"
		"\033=\033[1;2;3;4;5;6;7;8;9;1;2;3;4;5;6;7;31m\033[5\030a\033[2\r;7Hb"; *text != '\0'; text++) {
		char one[2] = {*text, '\0'};

		put64(one);
	}
	assert(screen64[2][1] == 'H' && screen64[2][3] == 'a' && screen64[1][6] == 'b');
	assert(colors_seen64[2][3] == 0x70 && screen64[0][0] == 0);
	put64("\033[3\xea\xb0\x80\xe0\033[H\xffz");
	assert(screen64[1][7] == 'H' && screen64[0][1] == 'z');

	/* Reports are typed in, visibly if there is echo, also over a preedit. */
	mode64(UNIX64_ECHO | UNIX64_ICANON, 0, 1, 0);
	put64("\033[5;12H\033[6n\033[5n");
	expect64(32, "\033[5;12R\033[0n");
	mode64(0, UNIX64_ECHO, 1, 0);
	con64.composing.state = 1;
	clear64();
	put64("\033[6nabc");
	assert(strcmp(screen64[0], "^[[1;1Rabc") == 0 && con64.overlay_drawn);
	hangul64_init(&con64.composing);
	console_overlay_hide64(&con64);
	expect64(32, "\033[1;1R");
	mode64(0, UNIX64_ICANON, 1, 0);
	put64("\033[31;7m");
}

static void hangup64(void)
{
	struct TTY64 *tty = con64.tty;

	tty->foreground = 9;
	sends64 = 0;
	type64("x\n");
	con64.hangup = 1;
	console64_tty_detach(&con64);
	assert(con64.tty == NULL && con64.close_requested && !con64.caret_wanted);
	assert(con64.color_fg == 7 && con64.color_bg == 0 && !con64.term.reverse);
	assert(sends64 == 4 && sent64[0] == 701 && sent64[1] == 718);
	assert(sent64[2] == 901 && sent64[3] == 918);
	assert(read64(8) == 0 && file64.ops->write(&file64, "a", 1) == -5);
	assert(tty_poll64(&file64) == (UNIX64_POLLIN | UNIX64_POLLHUP));
	assert(control64(UNIX64_TTY_GETPGRP, 0) == -5 && tty64_controlling() == NULL);
	console64_tty_detach(&con64);
	tty64_hangup(tty);
	assert(sends64 == 4 && tty->references == 1);
	file64.ops->release(&file64);
	assert(tty->references == 0);
	/* One group that is both hears it once. */
	sends64 = 0;
	tty = tty64_create(3, 3);
	tty64_hangup(tty);
	assert(sends64 == 2);
	tty64_put(tty);
	for (size_t i = 0; i < TTY64_MAX; i++) { assert(tty64_create(1, 1) != NULL); }
	assert(tty64_create(1, 1) == NULL);
	for (size_t i = 0; i < TTY64_MAX; i++) { tty64_put(&ttys64[i]); }
}

/* Another terminal, whose front end is a second open file. */
static struct UNIX_FILE64 master64, slave64;
static struct VFS_NODE64 node64 = {.identity = 77};

static int64_t on64(struct UNIX_FILE64 *file, uint64_t operation, uintptr_t argument)
{
	struct PROCESS64_FILE entry = {.used = 1, .shared = file};

	return tty64_control(&entry, operation, argument, 0);
}

static void master_expect64(const char *text)
{
	char buffer[PTY64_OUTPUT + 1] = {0};
	int64_t count = master64.ops->read(&master64, buffer, PTY64_OUTPUT);

	if (count != (int64_t) strlen(text) || strcmp(buffer, text) != 0) {
		fprintf(stderr, "master read %lld %s, want %s\n", (long long) count, buffer, text);
		assert(0);
	}
}

static void master_type64(const char *text)
{
	assert(master64.ops->write(&master64, text, strlen(text)) == (int64_t) strlen(text));
}

static void drain_master64(void)
{
	char buffer[PTY64_OUTPUT];

	assert(master64.ops->read(&master64, buffer, sizeof(buffer)) > 0);
}
static void read_line64(void)
{
	char buffer[64];

	assert(slave64.ops->read(&slave64, buffer, sizeof(buffer)) == 10);
}
static void write_x64(void) { assert(slave64.ops->write(&slave64, "x", 1) == 1); }
static void unlock64(void) { tty64_unlock(master64.tty); }
static void close_slave64(void) { slave64.ops->release(&slave64); }
static void close_master64(void) { master64.ops->release(&master64); }

static void pseudo64(void)
{
	static uint8_t ring[2][PTY64_OUTPUT];
	static char big[3 * PTY64_OUTPUT];
	struct TTY64 *tty, *others[TTY64_MAX];
	struct UNIX_WINSIZE64 size = {.rows = 3, .columns = 9};
	struct UNIX_FILE64 again = {.flags = PROCESS_FILE_NONBLOCK64};
	struct FILE_INFO64 info;
	uint32_t number;
	size_t count = 0;

	memset(big, 'b', sizeof(big));
	sends64 = background64 = 0;
	assert(pty64_open_master(&master64) == -12 && master64.ops == NULL);
	backing64 = ring[0];
	assert(pty64_open_master(&master64) == 0 && master64.ops == &pty_ops64);
	assert(master64.tty->attr.uid == 9 && master64.tty->attr.mode == (UNIX64_S_IFCHR | 0620));
	tty = master64.tty;
	backing64 = ring[1];
	number = (uint32_t) on64(&master64, UNIX64_TTY_NUMBER, 0);
	assert(tty == tty64_pseudo(number) && tty64_number(tty) == number);
	tty64_put(tty);
	assert(tty64_pseudo(TTY64_MAX) == NULL && pty64_open(&slave64, TTY64_MAX) == -2);
	master64.node = &node64;
	assert(master64.ops->stat(&master64, &info) == 0 && info.identity64 == 77);
	/* Before the first open the master waits; afterwards none left is EIO. */
	assert(master64.ops->poll(&master64) == UNIX64_POLLOUT);
	assert(master64.ops->read(&master64, big, 1) == -4);
	assert(pty64_open(&slave64, number) == 0 && slave64.tty == tty && tty->references == 2);

	/* Session: only a leader, only once each way. */
	process64.sid = process64.pid = process64.pgid = 20;
	process64.pid = 21;
	assert(on64(&slave64, UNIX64_TTY_CONTROL_SET, 0) == -1);
	assert(on64(&slave64, UNIX64_TTY_CONTROL_LEAVE, 0) == -25);
	process64.pid = 20;
	assert(on64(&slave64, UNIX64_TTY_GETPGRP, 0) == -25);
	assert(on64(&slave64, UNIX64_TTY_CONTROL_SET, 0) == 0);
	assert(on64(&slave64, UNIX64_TTY_CONTROL_SET, 0) == 0);
	assert(tty64_controlling() == tty && tty->foreground == 20);
	tty64_put(tty);
	process64.sid = process64.pid = 30;
	assert(on64(&slave64, UNIX64_TTY_CONTROL_SET, 0) == -1);
	assert(on64(&master64, UNIX64_TTY_GETPGRP, 0) == 20);
	assert(on64(&slave64, UNIX64_TTY_NUMBER, 0) == number);

	/* Lines, echo, output, signals and size through the master. */
	master_type64("hi\n");
	master_expect64("hi\r\n");
	process64.sid = process64.pid = process64.pgid = 20;
	assert(slave64.ops->read(&slave64, big, 9) == 3 && memcmp(big, "hi\n", 3) == 0);
	big[0] = big[1] = big[2] = 'b';
	assert(slave64.ops->write(&slave64, "a\nb", 3) == 3);
	assert(master64.ops->poll(&master64) == (UNIX64_POLLIN | UNIX64_POLLOUT));
	assert(master64.ops->read(&master64, big, 2) == 2 && memcmp(big, "a\r", 2) == 0);
	big[0] = big[1] = 'b';
	master_expect64("\nb");
	master_type64("\003");
	assert(sends64 == 1 && sent64[0] == 2002);
	master_expect64("^C");
	assert(on64(&master64, UNIX64_TTY_SETSIZE, (uintptr_t) &size) == 0);
	assert(sends64 == 2 && sent64[1] == 2028 && tty->rows == 3 && tty->columns == 9);

	/* A full ring stops the writer, not the echo, until it is read. */
	slave64.flags = PROCESS_FILE_NONBLOCK64;
	while (slave64.ops->write(&slave64, big, 256) == 256) { count += 256; }
	assert(count == PTY64_OUTPUT - 768 && slave64.ops->write(&slave64, big, 1) == -11);
	assert(!(slave64.ops->poll(&slave64) & UNIX64_POLLOUT));
	slave64.flags = 0;
	for (count = 0; count < 900; count++) { master_type64("e"); }
	assert(tty->out_count == PTY64_OUTPUT);
	assert(slave64.ops->write(&slave64, big, 1) == -4);
	sleeper64 = drain_master64;
	assert(slave64.ops->write(&slave64, big, 1) == 1);
	assert(slave64.ops->poll(&slave64) == UNIX64_POLLOUT);
	master_expect64("b");
	sleeper64 = write_x64;
	master_expect64("x");

	/* Busy output is only waited for, whatever the flags. */
	tty->head = tty->count = 0;
	master64.flags = PROCESS_FILE_NONBLOCK64;
	assert(tty64_try_lock(tty));
	sleeper64 = unlock64;
	master_type64("y");
	master_expect64("y");
	tty->count = 0;

	/* A full queue stops typing while there is a line to read. */
	tty->termios.lflag &= ~UNIX64_ECHO;
	master_type64("123456789\n");
	master64.flags = PROCESS_FILE_NONBLOCK64;
	assert(master64.ops->write(&master64, big, 2000) == TTY64_INPUT - 1 - 10);
	assert(master64.ops->write(&master64, big, 1) == -11);
	assert(master64.ops->poll(&master64) == 0);
	assert(master64.ops->read(&master64, big, 1) == -11);
	master64.flags = 0;
	sleeper64 = read_line64;
	assert(master64.ops->write(&master64, big, 1) == 1 && tty->ready == 0);
	/* An endless line loses its end instead of waiting for ever. */
	assert(master64.ops->write(&master64, big, 2000) == 2000 && tty->count == TTY64_INPUT - 1);
	master_type64("\n");
	assert(tty->ready == TTY64_INPUT);
	assert(slave64.ops->read(&slave64, big, 2000) == TTY64_INPUT);

	/* The last program leaves: what it wrote, then EIO; another may come. */
	assert(slave64.ops->write(&slave64, "end", 3) == 3);
	close_slave64();
	assert(master64.ops->poll(&master64) == (UNIX64_POLLIN | UNIX64_POLLHUP | UNIX64_POLLOUT));
	master_expect64("end");
	assert(master64.ops->read(&master64, big, 1) == -5);
	assert(pty64_open(&slave64, number) == 0);
	sleeper64 = close_slave64;
	assert(master64.ops->read(&master64, big, 1) == -5);
	assert(pty64_open(&slave64, number) == 0);

	/* The leader leaves, by request or by its end. */
	sends64 = 0;
	tty->foreground = 22;
	assert(on64(&slave64, UNIX64_TTY_CONTROL_LEAVE, 0) == 0);
	assert(sends64 == 2 && sent64[0] == 2201 && sent64[1] == 2218 && tty->session == 0);
	assert(tty64_controlling() == NULL && on64(&slave64, UNIX64_TTY_CONTROL_SET, 0) == 0);
	tty64_session_end(&(struct PROCESS64) {.pid = 21, .sid = 20});
	assert(tty->session == 20);
	tty64_session_end(&process64);
	assert(tty->session == 0 && sends64 == 4 && sent64[2] == 2001);
	tty64_session_end(&process64);
	assert(sends64 == 4 && on64(&slave64, UNIX64_TTY_CONTROL_SET, 0) == 0);

	/* One terminal a session; a console's stays until its program hangs it up. */
	others[0] = tty64_create(40, 40);
	assert(pty64_open_master(&again) == 0 && on64(&again, UNIX64_TTY_CONTROL_SET, 0) == -1);
	again.ops->release(&again);
	tty64_session_end(&(struct PROCESS64) {.pid = 40, .sid = 40});
	assert(others[0]->session == 40);
	tty64_put(others[0]);

	/* The master closes under a waiting writer. */
	while (pty64_room(tty)) { assert(slave64.ops->write(&slave64, big, 256) == 256); }
	sends64 = 0;
	sleeper64 = close_master64;
	assert(slave64.ops->write(&slave64, big, 1) == -5);
	assert(sends64 == 2 && sent64[0] == 2001 && tty64_pseudo(number) == NULL);
	assert(slave64.ops->read(&slave64, big, 1) == 0);
	assert(on64(&slave64, UNIX64_TTY_CONTROL_SET, 0) == -5);
	assert(tty->references == 1);
	close_slave64();
	assert(tty->references == 0);

	/* The slot's next user starts empty with the same buffer. */
	assert(pty64_open_master(&again) == 0 && again.tty == tty && tty->output == ring[0]);
	assert(again.ops->read(&again, big, 1) == -11);
	for (count = 0; count < TTY64_MAX; count++) {
		others[count] = tty64_create(0, 0);
		if (others[count] == NULL) { break; }
		assert(tty64_pseudo(tty64_number(others[count])) == NULL);
	}
	slave64.ops = NULL;
	assert(pty64_open_master(&slave64) == -11 && slave64.ops == NULL);
	while (count > 0) { tty64_put(others[--count]); }
	again.ops->release(&again);
	process64.sid = process64.pid = process64.pgid = 7;
}

int main(void)
{
	con64.width = COLUMNS64 * 8;
	con64.height = ROWS64 * 16;
	con64.slot_state = CONSOLE64_LIVE;
	console64_input_queue_init(&con64);
	file64.tty = tty64_create(7, 7);
	/* Typed before the program had the window. */
	assert(console64_post_input_key(&con64, 0x1e) == 0);
	console64_tty_attach(&con64, file64.tty);
	assert(file64.tty->count == 1 && file64.tty->references == 2 && sends64 == 1);
	type64("\n");
	expect64(8, "a\n");
	sends64 = 0;
	lines64();
	raw64();
	output64();
	jobs64();
	hangul64();
	escapes64();
	hangup64();
	pseudo64();
	assert(irq64 == 0 && leases64 == 0);
	puts("tty line discipline, jobs, keys, preedit and pseudoterminals: PASS");
	return 0;
}
