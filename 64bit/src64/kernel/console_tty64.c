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
	console_escape_reset64(con);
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
	console_escape_reset64(con);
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

void console64_tty_write(struct CONSOLE64 *con, struct TTY64 *tty, const char *bytes, size_t size)
{
	for (size_t i = 0; i < size; i++) {
		/* Echo of a report may have drawn it again. */
		console_overlay_hide64(con);
		console_escape_put64(con, tty, bytes[i]);
	}
	show_preedit64(con);
}
