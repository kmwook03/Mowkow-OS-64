/* Console window as the front end of a UNIX terminal. Keys become bytes here;
 * a syllable in composition is only drawn over the cursor and becomes bytes
 * when it is complete, so programs never see it.
 */
#include "console_internal64.h"
#include <arch/platform64.h>
#include <keyboard64.h>
#include <keymap64.h>
#include <tty64.h>

void console64_tty_attach(struct CONSOLE64 *con, struct TTY64 *tty)
{
	uint64_t irq;

	if (con == NULL || tty == NULL) { return; }
	if (con->raw_mode != 0) { console64_set_raw_con(con, 0); }
	irq = platform_irq_save64();
	tty->references++;
	tty->console = con;
	tty64_resize(tty, con->height / CONSOLE64_FONT_H, con->width / CONSOLE64_FONT_W);
	con->tty = tty;
	con->term_length = 0;
	hangul64_init(&con->composing);
	platform_irq_restore64(irq);
	console_cursor_wait64(con, 1);
	/* What was typed ahead belongs to the program. */
	console64_tty_pump(con);
}

void console64_tty_detach(struct CONSOLE64 *con)
{
	struct TTY64 *tty;
	uint64_t irq;

	if (con == NULL || con->tty == NULL) { return; }
	irq = platform_irq_save64();
	tty = con->tty;
	con->tty = NULL;
	tty->console = NULL;
	tty64_hangup(tty);
	tty64_put(tty);
	if (con->hangup) { con->close_requested = 1; }
	platform_irq_restore64(irq);
	console_cursor_wait64(con, 0);
	console_overlay_hide64(con);
	hangul64_init(&con->composing);
}

void console64_tty_pump(struct CONSOLE64 *con)
{
	uint64_t irq = platform_irq_save64();
	struct TTY64 *tty = con->tty;
	int locked = tty != NULL && tty64_try_lock(tty);

	platform_irq_restore64(irq);
	if (locked) { tty64_unlock(tty); }
}

int console64_tty_next_key(struct CONSOLE64 *con, uint16_t *key)
{
	struct EVENT64 event;

	while (fifo64_get(&con->keys, &event) == 0) {
		if (event.type != EVENT64_KEYBOARD) { continue; }
		*key = (uint16_t) event.data;
		return 1;
	}
	return 0;
}

/* A password must not show up while it is composed either. */
static void show_preedit64(struct CONSOLE64 *con)
{
	const struct TTY64 *tty = con->tty;

	if (con->composing.state != 0 && tty != NULL &&
		(tty->termios.lflag & (UNIX64_ECHO | UNIX64_ICANON)) != UNIX64_ICANON) {
		console_overlay_show64(con);
	}
}

static void compose64(struct CONSOLE64 *con, struct TTY64 *tty, char key)
{
	struct HANGUL64_FEED_RESULT feed;

	console_overlay_hide64(con);
	if (hangul64_feed(&con->composing, key, &feed) == 0) {
		tty64_input(tty, feed.committed, feed.committed_length);
		if (feed.passthrough != '\0') { tty64_input(tty, &feed.passthrough, 1); }
	}
	show_preedit64(con);
}

static const char *extended_key64(uint16_t key)
{
	switch (key) {
	case KEY64_UP: return "\033[A";
	case KEY64_DOWN: return "\033[B";
	case KEY64_RIGHT: return "\033[C";
	case KEY64_LEFT: return "\033[D";
	case KEY64_HOME: return "\033[H";
	case KEY64_END: return "\033[F";
	case KEY64_INSERT: return "\033[2~";
	case KEY64_DELETE: return "\033[3~";
	case KEY64_PGUP: return "\033[5~";
	case KEY64_PGDN: return "\033[6~";
	default: return "";
	}
}

void console64_tty_key(struct CONSOLE64 *con, struct TTY64 *tty, uint16_t key)
{
	int composing = con->composing.state != 0;
	const char *text;
	size_t length = 0;
	char c, bytes[2];

	if (keyboard64_track_modifier(key) != 0 || (key & 0x80) != 0) { return; }
	console_cursor_activity64(con);
	if (key == 0x0e && composing) {
		compose64(con, tty, '\b');
		return;
	}
	c = key == KEY64_KPENTER || key == 0x1c ? '\r' : key == (KEY64_EXT | 0x35) ? '/' :
		key == 0x0e ? 0x7f : key == 0x0f ? '\t' : key == 0x01 ? 0x1b : '\0';
	if (c == '\0' && (key & KEY64_EXT) != 0) {
		if (composing) { compose64(con, tty, '\0'); }
		text = extended_key64(key);
		while (text[length] != '\0') { length++; }
		/* The line editor would only store and echo the sequence. */
		if (!(tty->termios.lflag & UNIX64_ICANON)) { tty64_input(tty, text, length); }
		return;
	}
	if (c == '\0') {
		c = keymap64_translate((uint8_t) key, keyboard64_shift(), con->lang_hangul);
		if (c == '\0') { return; }
		if (keyboard64_shift() != 0 && c == ' ') {
			if (composing) { compose64(con, tty, '\0'); }
			console_toggle_language64(con);
			return;
		}
		if (keyboard64_ctrl() == 0 && keyboard64_alt() == 0 && con->lang_hangul != 0 &&
			console64_hangul_font() != NULL) {
			compose64(con, tty, c);
			return;
		}
		if (keyboard64_ctrl() != 0) {
			c = c == '?' ? 0x7f : c >= '@' || c == ' ' || c == '/' ? (char) (c & 0x1f) : c;
		}
	}
	if (composing) { compose64(con, tty, '\0'); }
	if (keyboard64_alt() != 0) { bytes[length++] = 0x1b; }
	bytes[length++] = c;
	tty64_input(tty, bytes, length);
}

/* A character may arrive in pieces: a pipe or a write can end anywhere. */
static void flush_text64(struct CONSOLE64 *con)
{
	if (con->term_length != 0) { console_put_char64(con, con->term_text, con->term_length); }
	con->term_length = 0;
}

static void put_byte64(struct CONSOLE64 *con, char byte)
{
	uint8_t value = (uint8_t) byte;
	uint8_t lead = (uint8_t) con->term_text[0];
	uint16_t column = con->cursor_x;

	if (con->term_length != 0 && (value & 0xc0) != 0x80) { flush_text64(con); }
	if (value >= 0x80) {
		con->term_text[con->term_length++] = byte;
		lead = (uint8_t) con->term_text[0];
		if (con->term_length >= (lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : lead >= 0xc0 ? 2 : 1)) {
			flush_text64(con);
		}
		return;
	}
	switch (byte) {
	case '\r': con->cursor_x = 0; break;
	case '\n':
		console_newline64(con);
		con->cursor_x = column;
		break;
	case '\b':
		if (column >= CONSOLE64_FONT_W) { con->cursor_x = column - CONSOLE64_FONT_W; }
		console_serial64(byte);
		break;
	case '\t':
		column = (uint16_t) ((column / (8 * CONSOLE64_FONT_W) + 1) * 8 * CONSOLE64_FONT_W);
		con->cursor_x = column < con->width ? column : (uint16_t) (con->width - CONSOLE64_FONT_W);
		console_serial64(byte);
		break;
	default:
		if (value >= 0x20 && value != 0x7f) { console_put_char64(con, &byte, 1); }
	}
}

void console64_tty_write(struct CONSOLE64 *con, const char *bytes, size_t size)
{
	console_overlay_hide64(con);
	for (size_t i = 0; i < size; i++) { put_byte64(con, bytes[i]); }
	show_preedit64(con);
}
