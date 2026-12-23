/* Output of UNIX programs on a console: text, controls and escape sequences.
 * What is not supported is swallowed whole rather than shown.
 */
#include "console_internal64.h"
#include <tty64.h>
#include <utf864.h>
#include <window64.h>

enum { TEXT64, ESCAPE64, CONTROL64, STRING64 };

/* The renderer keeps the cursor one cell past a full row until more text. */
static int column64(const struct CONSOLE64 *con)
{
	int columns = con->width / CONSOLE64_FONT_W, column = con->cursor_x / CONSOLE64_FONT_W;

	return column < columns ? column : columns - 1;
}

static void move64(struct CONSOLE64 *con, int row, int column)
{
	int rows = con->height / CONSOLE64_FONT_H, columns = con->width / CONSOLE64_FONT_W;

	row = row >= rows ? rows - 1 : row;
	column = column >= columns ? columns - 1 : column;
	con->cursor_y = (uint16_t) ((row > 0 ? row : 0) * CONSOLE64_FONT_H);
	con->cursor_x = (uint16_t) ((column > 0 ? column : 0) * CONSOLE64_FONT_W);
}

static void colors64(struct CONSOLE64 *con)
{
	con->color_fg = CONSOLE64_FG_DEFAULT;
	con->color_bg = CONSOLE64_BG_DEFAULT;
	con->term.reverse = 0;
}

static void save64(struct CONSOLE64 *con)
{
	con->term.saved_x = con->cursor_x;
	con->term.saved_y = con->cursor_y;
	con->term.saved_fg = con->color_fg;
	con->term.saved_bg = con->color_bg;
	con->term.saved_reverse = con->term.reverse;
}

static void restore64(struct CONSOLE64 *con)
{
	/* The window may have shrunk since. */
	move64(con, con->term.saved_y / CONSOLE64_FONT_H, con->term.saved_x / CONSOLE64_FONT_W);
	con->color_fg = con->term.saved_fg;
	con->color_bg = con->term.saved_bg;
	con->term.reverse = con->term.saved_reverse;
}

void console_escape_reset64(struct CONSOLE64 *con)
{
	con->term = (struct CONSOLE_TERM64) {0};
	colors64(con);
	save64(con);
	con->term.saved_x = con->term.saved_y = 0;
}

/* A character may arrive in pieces: a pipe or a write can end anywhere. */
static void flush_text64(struct CONSOLE64 *con)
{
	int length = con->term.length;
	uint8_t color = con->color_fg;
	uint32_t unicode;
	size_t used;

	con->term.length = 0;
	if (length == 0) { return; }
	(void) utf8_decode64(con->term.text, (size_t) length, &unicode, &used);
	/* Wrap first, as a scroll must not fill with the reversed color. */
	if (con->cursor_x + (utf8_wide64(unicode) ? CONSOLE64_HANGUL_W : CONSOLE64_FONT_W) >
		con->width) { console_newline64(con); }
	if (con->term.reverse) {
		con->color_fg = con->color_bg;
		con->color_bg = color;
	}
	console_put_char64(con, con->term.text, length);
	if (con->term.reverse) {
		con->color_bg = con->color_fg;
		con->color_fg = color;
	}
}

static void put_text64(struct CONSOLE64 *con, uint8_t byte)
{
	uint8_t lead;

	if ((byte & 0xc0) != 0x80) { flush_text64(con); }
	con->term.text[con->term.length++] = (char) byte;
	lead = (uint8_t) con->term.text[0];
	if (con->term.length >= (lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1)) {
		flush_text64(con);
	}
}

static void put_control64(struct CONSOLE64 *con, char byte)
{
	uint16_t x = con->cursor_x;

	switch (byte) {
	case '\r': con->cursor_x = 0; break;
	case '\n':
	case '\v':
	case '\f':
		console_newline64(con);
		con->cursor_x = x;
		break;
	case '\b':
		if (x >= CONSOLE64_FONT_W) { con->cursor_x = x - CONSOLE64_FONT_W; }
		console_serial64(byte);
		break;
	case '\t':
		move64(con, con->cursor_y / CONSOLE64_FONT_H, (column64(con) / 8 + 1) * 8);
		console_serial64(byte);
		break;
	}
}

/* EL within the cursor's row, ED with the rows on that side of it. */
static void erase_screen64(struct CONSOLE64 *con, int mode, int rows_too)
{
	uint32_t row = con->cursor_y / CONSOLE64_FONT_H, column = (uint32_t) column64(con);

	switch (mode) {
	case 0:
		console_clear_cells64(con, row, column, 1, UINT32_MAX);
		if (rows_too) { console_clear_cells64(con, row + 1, 0, UINT32_MAX, UINT32_MAX); }
		break;
	case 1:
		console_clear_cells64(con, row, 0, 1, column + 1);
		if (rows_too) { console_clear_cells64(con, 0, 0, row, UINT32_MAX); }
		break;
	case 2:
		console_clear_cells64(con, rows_too ? 0 : row, 0, rows_too ? UINT32_MAX : 1, UINT32_MAX);
		break;
	}
}

/* Eight ANSI colors are the palette's first eight, dark gray its last. */
static void rendition64(struct CONSOLE64 *con)
{
	for (uint32_t i = 0; i <= con->term.last; i++) {
		uint16_t value = con->term.numbers[i];

		if (value == 0) { colors64(con); }
		else if (value == 7 || value == 27) { con->term.reverse = value == 7; }
		else if (value >= 30 && value <= 37) { con->color_fg = (uint8_t) (value - 30); }
		else if (value == 39) { con->color_fg = CONSOLE64_FG_DEFAULT; }
		else if (value >= 40 && value <= 47) { con->color_bg = (uint8_t) (value - 40); }
		else if (value == 49) { con->color_bg = CONSOLE64_BG_DEFAULT; }
		else if (value == 90) { con->color_fg = COL64_848484; }
		else if (value > 90 && value <= 97) { con->color_fg = (uint8_t) (value - 90); }
		else if (value == 100) { con->color_bg = COL64_848484; }
		else if (value > 100 && value <= 107) { con->color_bg = (uint8_t) (value - 100); }
		else if (value == 38 || value == 48) {
			/* 256 and true colors: step over 5;n or 2;r;g;b. */
			uint16_t kind = i < con->term.last ? con->term.numbers[i + 1] : 0;

			i += kind == 5 ? 2 : kind == 2 ? 4 : 0;
		}
	}
}

/* Answers come in as if typed. */
static void report64(struct CONSOLE64 *con, struct TTY64 *tty, int what)
{
	const int values[2] = {con->cursor_y / CONSOLE64_FONT_H + 1, column64(con) + 1};
	char text[16] = "\033[";
	size_t length = 2;

	if (what == 5) {
		tty64_input(tty, "\033[0n", 4);
		return;
	}
	if (what != 6) { return; }
	for (int i = 0; i < 2; i++) {
		if (values[i] >= 100) { text[length++] = (char) ('0' + values[i] / 100 % 10); }
		if (values[i] >= 10) { text[length++] = (char) ('0' + values[i] / 10 % 10); }
		text[length++] = (char) ('0' + values[i] % 10);
		text[length++] = i == 0 ? ';' : 'R';
	}
	tty64_input(tty, text, length);
}

static void run_control64(struct CONSOLE64 *con, struct TTY64 *tty, char final)
{
	const uint16_t *numbers = con->term.numbers;
	int row = con->cursor_y / CONSOLE64_FONT_H, column = column64(con);
	int count = numbers[0] != 0 ? numbers[0] : 1, second = numbers[1] != 0 ? numbers[1] : 1;

	if (con->term.mark == '?') {
		if ((final == 'h' || final == 'l') && numbers[0] == 25) {
			console_cursor_wait64(con, final == 'h');
		}
		return;
	}
	if (con->term.mark != 0) { return; }
	switch (final) {
	case 'A': move64(con, row - count, column); break;
	case 'B': move64(con, row + count, column); break;
	case 'C': move64(con, row, column + count); break;
	case 'D': move64(con, row, column - count); break;
	case 'G': move64(con, row, count - 1); break;
	case 'd': move64(con, count - 1, column); break;
	case 'H':
	case 'f': move64(con, count - 1, second - 1); break;
	case 'J': erase_screen64(con, numbers[0], 1); break;
	case 'K': erase_screen64(con, numbers[0], 0); break;
	case 'm': rendition64(con); break;
	case 'n': report64(con, tty, numbers[0]); break;
	}
}

static void run_escape64(struct CONSOLE64 *con, char final)
{
	switch (final) {
	case '7': save64(con); break;
	case '8': restore64(con); break;
	case 'c':
		console_escape_reset64(con);
		console_clear_screen64(con);
		console_cursor_wait64(con, 1);
		break;
	}
}

static void control_byte64(struct CONSOLE64 *con, struct TTY64 *tty, char byte)
{
	uint16_t *number = &con->term.numbers[con->term.last];

	if (byte >= '0' && byte <= '9') {
		/* Larger than any screen is all that matters. */
		if (*number < 1000) { *number = (uint16_t) (*number * 10 + byte - '0'); }
	} else if (byte == ';') {
		if (con->term.last + 1 < CONSOLE64_NUMBERS) { con->term.last++; }
		else { con->term.mark = '!'; }
	} else if (byte < '@') {
		/* Private marks and intermediates select other sequences. */
		con->term.mark = byte;
	} else {
		con->term.state = TEXT64;
		run_control64(con, tty, byte);
	}
}

void console_escape_put64(struct CONSOLE64 *con, struct TTY64 *tty, char byte)
{
	uint8_t value = (uint8_t) byte;

	if (value == 0x1b) {
		flush_text64(con);
		con->term.state = ESCAPE64;
		con->term.mark = 0;
	} else if (con->term.state == STRING64) {
		if (byte == '\a') { con->term.state = TEXT64; }
	} else if (value < 0x20 || value == 0x7f) {
		flush_text64(con);
		/* CAN and SUB give a sequence up; others act within it. */
		if (value == 0x18 || value == 0x1a) { con->term.state = TEXT64; }
		put_control64(con, byte);
	} else if (con->term.state == TEXT64 || value >= 0x80) {
		con->term.state = TEXT64;
		put_text64(con, value);
	} else if (con->term.state == CONTROL64) {
		control_byte64(con, tty, byte);
	} else if (byte == '[') {
		con->term.state = CONTROL64;
		con->term.last = 0;
		for (int i = 0; i < CONSOLE64_NUMBERS; i++) { con->term.numbers[i] = 0; }
	} else if (byte == ']' || byte == 'P' || byte == 'X' || byte == '^' || byte == '_') {
		con->term.state = STRING64;
	} else if (value >= 0x30) {
		con->term.state = TEXT64;
		/* The final byte of ESC ( B and the like is no command. */
		if (con->term.mark == 0) { run_escape64(con, byte); }
	} else {
		con->term.mark = byte;
	}
}
