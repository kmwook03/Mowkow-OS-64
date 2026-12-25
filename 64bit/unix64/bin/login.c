/* Users in one program, which acts by the name it was called:
 *   login [NAME]  ask for a name and password, then become the user's shell
 *   su [NAME]     become the shell of a user, root if none is named
 *   passwd [NAME] set a password
 *   id            show who this is
 * All but id are for root: without set-ID programs no user can become another,
 * so changing users means leaving the shell and logging in again.
 *
 * Hashes are in /etc/shadow, which only root reads; anything there but a "$5$"
 * hash locks the account. While no account has a password, login opens root's
 * shell without asking: nobody could log in to set one.
 */
#include "lib.h"
#include "sha256crypt.h"

#define TEXT_SIZE 16384
#define LINE_SIZE 512
#define FIELDS 9
#define SHADOW "/etc/shadow"

struct account {
	char line[LINE_SIZE];
	char *fields[FIELDS];
	const char *name, *home, *shell;
	uint32_t uid, gid;
};

static char users[TEXT_SIZE], groups[TEXT_SIZE], shadows[TEXT_SIZE];
static const char *program = "login";

static int fail(const char *text)
{
	(void) put(2, program);
	(void) put(2, ": ");
	(void) put(2, text);
	(void) put(2, "\n");
	return 1;
}

/* A whole file as text; one that does not fit is EFBIG. */
static int64_t read_file(const char *path, char *text)
{
	int64_t fd = call(UNIX64_SYS_OPEN, ADDRESS(path), UNIX64_OPEN_CLOEXEC, 0, 0), count;
	size_t size = 0;

	text[0] = '\0';
	if (fd < 0) { return fd; }
	do {
		count = call(UNIX64_SYS_READ, (uint64_t) fd, ADDRESS(text + size), TEXT_SIZE - size, 0);
		if (count > 0) { size += (size_t) count; }
	} while ((count > 0 && size < TEXT_SIZE) || count == -4);
	(void) call(UNIX64_SYS_CLOSE, (uint64_t) fd, 0, 0, 0);
	if (size == TEXT_SIZE) { count = -27; }
	text[count < 0 ? 0 : size] = '\0';
	return count;
}

/* Copy the next line of *text, cut into fields at ':'. Returns how many there
 * are, 0 for a line that is too long or has too many, or -1 after the last.
 */
static int next_line(const char **text, char *line, char **fields)
{
	size_t size = 0;
	int count = 1;

	if (**text == '\0') { return -1; }
	fields[0] = line;
	for (; **text != '\0' && **text != '\n'; (*text)++) {
		if (size + 1 >= LINE_SIZE) { count = 0; }
		if (count == 0) { continue; }
		line[size++] = **text;
		if (**text == ':') {
			line[size - 1] = '\0';
			if (count == FIELDS) { count = 0; continue; }
			fields[count++] = line + size;
		}
	}
	line[size] = '\0';
	if (**text == '\n') { (*text)++; }
	return count;
}

/* The account called `name`, or with NULL the one of `uid`. */
static int find_user(const char *name, uint32_t uid, struct account *user)
{
	const char *text = users;
	int count;

	while ((count = next_line(&text, user->line, user->fields)) >= 0) {
		int64_t ids[2];

		if (count != 7) { continue; }
		ids[0] = number(user->fields[2]);
		ids[1] = number(user->fields[3]);
		if (ids[0] < 0 || ids[1] < 0 || user->fields[0][0] == '\0' ||
			(name != NULL ? !equal(user->fields[0], name) : ids[0] != uid)) { continue; }
		user->name = user->fields[0];
		user->uid = (uint32_t) ids[0];
		user->gid = (uint32_t) ids[1];
		user->home = user->fields[5][0] != '\0' ? user->fields[5] : "/";
		user->shell = user->fields[6][0] != '\0' ? user->fields[6] : "/bin/sh";
		return 1;
	}
	return 0;
}

/* A hash somebody could log in with: what sha256_crypt() writes. */
static int is_hash(const char *text)
{
	int salt = crypt_salt(text);

	return salt > 0 && text[3 + salt] == '$' && length(text) == (size_t) salt + 47;
}

/* The hash of `name`, or with NULL anybody's; "" if there is none. */
static const char *find_hash(const char *name)
{
	static char line[LINE_SIZE];
	const char *text = shadows;
	char *fields[FIELDS];
	int count;

	while ((count = next_line(&text, line, fields)) >= 0) {
		if (count >= 2 && (name != NULL ? equal(fields[0], name) : is_hash(fields[1]))) {
			return is_hash(fields[1]) ? fields[1] : "";
		}
	}
	return "";
}

/* As much work for an account that is locked or does not exist. */
static int right_password(const char *password, const char *hash)
{
	char made[CRYPT_SIZE];
	int known = hash[0] != '\0', different = 0;

	if (sha256_crypt(password, known ? hash : "$5$0123456789abcdef", made) != 0 || !known) {
		return 0;
	}
	for (size_t i = 0; i <= length(made); i++) { different |= made[i] ^ hash[i]; }
	return different == 0;
}

/* A line from the terminal, unseen if `hidden`: its length, -1 at the end of
 * the input. What does not fit gives "", which nobody has for a password.
 */
static int64_t ask(const char *question, char *answer, size_t room, int hidden)
{
	struct UNIX_TERMIOS64 settings, quiet;
	size_t size = 0;
	int64_t count;
	int restore = hidden && terminal(0, UNIX64_TTY_GETATTR, ADDRESS(&settings)) == 0;

	(void) put(1, question);
	if (restore) {
		quiet = settings;
		quiet.lflag &= ~(uint32_t) UNIX64_ECHO;
		(void) terminal(0, UNIX64_TTY_SETATTR, ADDRESS(&quiet));
	}
	for (;;) {
		char c;

		count = call(UNIX64_SYS_READ, 0, ADDRESS(&c), 1, 0);
		if (count == -4) { continue; }
		if (count != 1 || c == '\n') { break; }
		if (size < room) { answer[size] = c; }
		size++;
	}
	if (restore) {
		(void) terminal(0, UNIX64_TTY_SETATTR, ADDRESS(&settings));
		(void) put(1, "\n");
	}
	if (count != 1) { return -1; }
	if (size >= room) { size = 0; }
	answer[size] = '\0';
	return (int64_t) size;
}

/* Take the groups and IDs of `user`, in that order, for good. */
static int64_t become(const struct account *user)
{
	uint32_t list[UNIX64_GROUPS_MAX] = {user->gid};
	const char *text = groups;
	char line[LINE_SIZE], *fields[FIELDS];
	uint64_t count = 1;
	int64_t error;
	int found;

	while ((found = next_line(&text, line, fields)) >= 0) {
		int64_t gid = found == 4 ? number(fields[2]) : -1;
		int member = 0;

		if (gid < 0 || (uint32_t) gid == user->gid) { continue; }
		for (char *at = fields[3], *name = at; !member; at++) {
			int last = *at == '\0';

			if (!last && *at != ',') { continue; }
			*at = '\0';
			member = equal(name, user->name);
			name = at + 1;
			if (last) { break; }
		}
		if (!member) { continue; }
		if (count == UNIX64_GROUPS_MAX) { return -7; }
		list[count++] = (uint32_t) gid;
	}
	error = call(UNIX64_SYS_SET_GROUPS, count, ADDRESS(list), 0, 0);
	if (error == 0) {
		error = call(UNIX64_SYS_SET_IDS, UNIX64_IDS_GROUP, user->gid, user->gid, user->gid);
	}
	if (error == 0) {
		error = call(UNIX64_SYS_SET_IDS, UNIX64_IDS_USER, user->uid, user->uid, user->uid);
	}
	return error;
}

static char *variable(char *output, const char *name, const char *value)
{
	memcpy(output, name, length(name));
	memcpy(output + length(name), value, length(value) + 1);
	return output;
}

/* Become the shell of `user`; returns only on failure. */
static int start_shell(const struct account *user)
{
	static const unsigned int signals[] = {
		UNIX64_SIGINT, UNIX64_SIGQUIT, UNIX64_SIGTSTP, UNIX64_SIGTTIN, UNIX64_SIGTTOU,
	};
	char text[4][LINE_SIZE + 8];
	char *const environment[] = {
		"PATH=/bin", variable(text[0], "HOME=", user->home),
		variable(text[1], "SHELL=", user->shell), variable(text[2], "USER=", user->name),
		variable(text[3], "LOGNAME=", user->name), NULL,
	};
	const char *name = user->shell;
	int64_t error = become(user);

	if (error != 0) {
		complain(program, user->name, error);
		return 1;
	}
	(void) call(UNIX64_SYS_UMASK, 022, 0, 0, 0);
	/* As the user, who may not get into a directory that root could. */
	error = call(UNIX64_SYS_CHDIR, ADDRESS(user->home), 0, 0, 0);
	if (error != 0) {
		complain(program, user->home, error);
		(void) call(UNIX64_SYS_CHDIR, ADDRESS("/"), 0, 0, 0);
	}
	for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++) {
		handle(signals[i], UNIX64_SIG_DFL);
	}
	for (const char *at = name; *at != '\0'; at++) {
		if (*at == '/') { name = at + 1; }
	}
	const char *const arguments[] = {name, NULL};

	error = call(UNIX64_SYS_EXECVE, ADDRESS(user->shell), ADDRESS(arguments),
		ADDRESS(environment), 0);
	complain(program, user->shell, error);
	return 127;
}

static int log_in(const char *name)
{
	static struct account user;
	char typed[64], password[CRYPT_KEY_MAX + 1];
	int64_t error = read_file(SHADOW, shadows);

	/* Only a file that is not there means no passwords; any other failure
	 * must not open root's shell.
	 */
	if (error != 0 && error != -2) {
		complain(program, SHADOW, error);
		return 1;
	}
	if (name == NULL && find_hash(NULL)[0] == '\0') {
		if (!find_user(NULL, 0, &user)) {
			user = (struct account) {.name = "root", .home = "/", .shell = "/bin/sh"};
		}
		return start_shell(&user);
	}
	/* A shell left behind by a signal here would read the password. */
	handle(UNIX64_SIGINT, UNIX64_SIG_IGN);
	handle(UNIX64_SIGQUIT, UNIX64_SIG_IGN);
	handle(UNIX64_SIGTSTP, UNIX64_SIG_IGN);
	for (int attempt = 0; attempt < 3; attempt++) {
		int right;

		if (name != NULL) {
			(void) put(1, name);
			(void) put(1, "의 ");
		} else if (ask("사용자: ", typed, sizeof(typed), 0) < 0) {
			(void) put(1, "\n");
			return 1;
		}
		if (ask("비밀번호: ", password, sizeof(password), 1) < 0) { return 1; }
		right = right_password(password, find_hash(name != NULL ? name : typed));
		memset(password, 0, sizeof(password));
		if (right && find_user(name != NULL ? name : typed, 0, &user)) {
			return start_shell(&user);
		}
		(void) call(UNIX64_SYS_POLL, 0, 0, 2000, 0);
		(void) put(1, "로그인할 수 없습니다.\n");
	}
	return 1;
}

/* Salts need to differ, not to be secret, so clocks and what is there do. */
static void make_salt(const char *name, char *setting)
{
	struct { struct UNIX_TIMESPEC64 times[2]; int64_t pid; } now = {0};
	uint8_t digest[SHA256_SIZE];
	struct sha256 hash;

	(void) call(UNIX64_SYS_CLOCK_GET, ADDRESS(&now.times[0]), UNIX64_CLOCK_REALTIME, 0, 0);
	(void) call(UNIX64_SYS_CLOCK_GET, ADDRESS(&now.times[1]), UNIX64_CLOCK_MONOTONIC, 0, 0);
	now.pid = call(UNIX64_SYS_GETPID, 0, 0, 0, 0);
	sha256_begin(&hash);
	sha256_add(&hash, &now, sizeof(now));
	sha256_add(&hash, name, length(name));
	sha256_add(&hash, shadows, length(shadows));
	sha256_end(&hash, digest);
	memcpy(setting, "$5$", 3);
	for (int i = 0; i < CRYPT_SALT_MAX; i++) { setting[3 + i] = crypt_digits[digest[i] & 63]; }
	setting[3 + CRYPT_SALT_MAX] = '\0';
}

/* /etc/shadow again with another hash for `name`, whose other fields stay. */
static int64_t write_shadow(int64_t fd, const char *name, const char *hash)
{
	const char *text = shadows;
	int64_t error = 0;
	int written = 0;

	while (*text != '\0' && error == 0) {
		const char *rest = text;
		size_t size = 0, same = 0;

		while (text[size] != '\0' && text[size] != '\n') { size++; }
		while (name[same] != '\0' && text[same] == name[same]) { same++; }
		if (name[same] == '\0' && text[same] == ':' && !written) {
			written = 1;
			rest = text + same + 1;
			while (rest < text + size && *rest != ':') { rest++; }
			error = put_bytes((int) fd, text, same + 1);
			if (error == 0) { error = put((int) fd, hash); }
		}
		if (error == 0) { error = put_bytes((int) fd, rest, (size_t) (text + size - rest)); }
		if (error == 0) { error = put((int) fd, "\n"); }
		text += size + (text[size] == '\n');
	}
	if (error == 0 && !written) {
		error = put((int) fd, name);
		if (error == 0) { error = put((int) fd, ":"); }
		if (error == 0) { error = put((int) fd, hash); }
		if (error == 0) { error = put((int) fd, ":::::::\n"); }
	}
	return error;
}

/* NOTE: two at once keep only the later one's change; lock when users can run
 * this themselves.
 */
static int set_password(const char *name)
{
	char first[CRYPT_KEY_MAX + 1], second[CRYPT_KEY_MAX + 1], hash[CRYPT_SIZE];
	char setting[4 + CRYPT_SALT_MAX], path[40] = SHADOW ".";
	int64_t error = read_file(SHADOW, shadows), fd;

	if (error != 0 && error != -2) {
		complain(program, SHADOW, error);
		return 1;
	}
	if (ask("새 비밀번호: ", first, sizeof(first), 1) <= 0) {
		return fail("비밀번호가 비어 있거나 너무 깁니다");
	}
	if (ask("다시: ", second, sizeof(second), 1) < 0 || !equal(first, second)) {
		return fail("비밀번호가 서로 다릅니다");
	}
	make_salt(name, setting);
	(void) sha256_crypt(first, setting, hash);
	/* A new file under its own name, then one step over the old one. */
	(void) decimal(path + length(path), (uint64_t) call(UNIX64_SYS_GETPID, 0, 0, 0, 0));
	(void) call(UNIX64_SYS_UNLINK, ADDRESS(path), 0, 0, 0);
	fd = call(UNIX64_SYS_OPEN, ADDRESS(path), UNIX64_OPEN_WRONLY | UNIX64_OPEN_CREAT |
		UNIX64_OPEN_EXCL | UNIX64_OPEN_MODE | UNIX64_OPEN_CLOEXEC, 0600, 0);
	error = fd;
	if (fd >= 0) {
		error = write_shadow(fd, name, hash);
		if (error == 0) { error = call(UNIX64_SYS_FSYNC, (uint64_t) fd, 0, 0, 0); }
		(void) call(UNIX64_SYS_CLOSE, (uint64_t) fd, 0, 0, 0);
		if (error == 0) { error = call(UNIX64_SYS_RENAME, ADDRESS(path), ADDRESS(SHADOW), 0, 0); }
		if (error != 0) { (void) call(UNIX64_SYS_UNLINK, ADDRESS(path), 0, 0, 0); }
	}
	if (error != 0) {
		complain(program, SHADOW, error);
		return 1;
	}
	(void) put(1, "비밀번호를 바꿨습니다.\n");
	return 0;
}

/* "what=ID(name)", the name being the one in `text`, if any. */
static void show_id(const char *what, uint32_t id, const char *text)
{
	char line[LINE_SIZE], *fields[FIELDS], digits[21];
	int count;

	(void) put(1, what);
	(void) decimal(digits, id);
	(void) put(1, digits);
	while ((count = next_line(&text, line, fields)) >= 0) {
		if (count < 4 || number(fields[2]) != id) { continue; }
		(void) put(1, "(");
		(void) put(1, fields[0]);
		(void) put(1, ")");
		return;
	}
}

static int show_ids(const struct UNIX_CREDENTIALS64 *self)
{
	show_id("uid=", self->uid[UNIX64_ID_EFFECTIVE], users);
	show_id(" gid=", self->gid[UNIX64_ID_EFFECTIVE], groups);
	for (uint32_t i = 0; i < self->group_count; i++) {
		show_id(i == 0 ? " groups=" : ",", self->groups[i], groups);
	}
	return put(1, "\n") != 0;
}

int main(int argc, char **argv, char **envp)
{
	static struct account user;
	struct UNIX_CREDENTIALS64 self;
	const char *name = argc > 1 ? argv[1] : NULL;
	int64_t error;

	(void) envp;
	for (const char *at = argc > 0 ? argv[0] : ""; *at != '\0'; at++) {
		if (at == argv[0] || *at == '/') { program = *at == '/' ? at + 1 : at; }
	}
	(void) call(UNIX64_SYS_CREDENTIALS, ADDRESS(&self), 0, 0, 0);
	/* Without these files there are no users but root. */
	error = read_file("/etc/passwd", users);
	if (error == 0 || error == -2) { error = read_file("/etc/group", groups); }
	if (error != 0 && error != -2) {
		complain(program, "/etc", error);
		return 1;
	}
	if (named_as(program, "id", "사용자정보")) { return show_ids(&self); }
	if (argc > 2) { return fail("사용자는 하나만 적습니다"); }
	if (self.uid[UNIX64_ID_EFFECTIVE] != 0) {
		return fail("root만 할 수 있습니다. exit로 나가 다시 로그인하십시오");
	}
	if (named_as(program, "login", "로그인")) { return log_in(name); }
	if (name == NULL ? !find_user(NULL, 0, &user) : !find_user(name, 0, &user)) {
		return fail("그런 사용자가 없습니다");
	}
	return named_as(program, "su", "사용자전환") ? start_shell(&user) :
		named_as(program, "passwd", "비밀번호") ? set_password(user.name) : fail("잘못된 이름으로 실행했습니다");
}
