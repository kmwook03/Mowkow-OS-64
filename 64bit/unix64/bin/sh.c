/* A small shell: commands, pipelines, lists, redirection and job control. It
 * has no variables, patterns or scripts; BusyBox ash is to bring those.
 */
#include "lib.h"

#define LINE_SIZE 1024
#define WORDS 64
#define STAGES 8
#define JOBS 8
#define REDIRECTS 8

enum { WORD = 'w', APPEND = 'a', DUPLICATE = 'd', AND = 'A', OR = 'O' };

/* fd belongs to a redirection, text to a word or a redirection's target. */
struct token {
	char type;
	int fd;
	char *text;
};

struct stage {
	char *argv[WORDS + 1];
	struct token redirects[REDIRECTS];
	int words, redirect_count;
};

/* A pipeline as one process group; pids of processes gone are 0. */
struct job {
	int64_t group;
	int64_t pids[STAGES];
	int count, alive, stopped, status;
	char text[64];
};

static struct stage stages[STAGES];
static struct job jobs[JOBS];
static char **environment;
static const char *home;
static size_t home_size;
static int interactive, last_status;
static volatile int interrupted;
static int64_t shell_group;
static struct UNIX_TERMIOS64 settings;

static int is_one_of(char c, const char *set)
{
	while (*set != '\0' && *set != c) { set++; }
	return *set != '\0';
}

static int syntax(const char *text)
{
	(void) put(2, "sh: ");
	(void) put(2, text);
	(void) put(2, "\n");
	last_status = 2;
	return -1;
}

/* Tokens up to and with the next ; & && or ||, or the line's end. Returns how
 * many, or -1. $? stands for the status now, thus this goes piece by piece.
 */
static int split(const char **line, struct token *tokens)
{
	static char text[4 * LINE_SIZE];
	const char *in = *line;
	char *out = text;
	char *const limit = text + sizeof(text);
	int count = 0, ended = 0;

	while (!ended) {
		struct token *token = &tokens[count];
		char quote = '\0', c;

		while (*in == ' ' || *in == '\t') { in++; }
		if (*in == '\0' || *in == '#') {
			while (*in != '\0') { in++; }
			break;
		}
		if (count == WORDS) { return syntax("단어가 너무 많습니다"); }
		count++;
		*token = (struct token) {.type = WORD, .fd = -1, .text = out};
		if (*in >= '0' && *in <= '9' && (in[1] == '<' || in[1] == '>')) {
			token->fd = *in++ - '0';
		}
		if (is_one_of(*in, "|&;<>")) {
			c = token->type = *in++;
			if (token->fd < 0) { token->fd = c != '<'; }
			if (*in == c && is_one_of(c, "|&>")) {
				token->type = c == '|' ? OR : c == '&' ? AND : APPEND;
				in++;
			} else if (c == '>' && *in == '&') {
				token->type = DUPLICATE;
				in++;
			}
			ended = is_one_of(token->type, ";&AO");
			continue;
		}
		/* Expand only at the start of a raw word, before removing quotes.
		 * The bytes from HOME are literal even if they contain operators.
		 */
		if (home && *in == '~' && (!in[1] || is_one_of(in[1], "/ \t|&;<>"))) {
			size_t size = home_size == 1 && in[1] == '/' ? 0 : home_size;

			if (size >= (size_t) (limit - out)) { return syntax("확장한 줄이 너무 깁니다"); }
			memcpy(out, home, size);
			out += size;
			in++;
		}
		while (*in != '\0' && (quote != '\0' || !is_one_of(*in, " \t|&;<>"))) {
			if (quote != '\0' ? *in == quote : is_one_of(*in, "'\"")) {
				quote = quote != '\0' ? '\0' : *in;
				in++;
			} else if (*in == '$' && in[1] == '?' && quote != '\'') {
				char digits[21];
				size_t size = decimal(digits, (uint64_t) last_status);

				if (size >= (size_t) (limit - out)) { return syntax("확장한 줄이 너무 깁니다"); }
				memcpy(out, digits, size);
				out += size;
				in += 2;
			} else {
				if (*in == '\\' && quote != '\'' && in[1] != '\0') { in++; }
				if (out == limit) { return syntax("확장한 줄이 너무 깁니다"); }
				*out++ = *in++;
			}
		}
		if (quote != '\0') { return syntax("따옴표가 닫히지 않았습니다"); }
		if (out == limit) { return syntax("확장한 줄이 너무 깁니다"); }
		*out++ = '\0';
	}
	*line = in;
	return count;
}

/* Fill stages; returns how many, or -1. */
static int parse(struct token *tokens, int count)
{
	int used = 1;
	struct stage *stage = stages;

	stage->words = stage->redirect_count = 0;
	for (int i = 0; i < count; i++) {
		if (tokens[i].type == WORD) {
			stage->argv[stage->words++] = tokens[i].text;
		} else if (tokens[i].type == '|') {
			if (stage->words == 0) { return syntax("| 앞에 명령이 없습니다"); }
			if (used == STAGES) { return syntax("파이프가 너무 깁니다"); }
			stage->argv[stage->words] = NULL;
			stage = &stages[used++];
			stage->words = stage->redirect_count = 0;
		} else {
			if (i + 1 == count || tokens[i + 1].type != WORD) {
				return syntax("리다이렉션 대상이 없습니다");
			}
			if (stage->redirect_count == REDIRECTS) {
				return syntax("리다이렉션이 너무 많습니다");
			}
			stage->redirects[stage->redirect_count] = tokens[i];
			stage->redirects[stage->redirect_count++].text = tokens[++i].text;
		}
	}
	if (stage->words == 0) { return syntax("명령이 없습니다"); }
	stage->argv[stage->words] = NULL;
	return used;
}

static int redirect(const struct stage *stage)
{
	for (int i = 0; i < stage->redirect_count; i++) {
		const struct token *token = &stage->redirects[i];
		int64_t source, result;

		if (token->type == DUPLICATE) {
			source = number(token->text);
		} else {
			source = call(UNIX64_SYS_OPEN, ADDRESS(token->text), token->type == '<' ? 0 :
				UNIX64_OPEN_WRONLY | UNIX64_OPEN_CREAT |
				(token->type == APPEND ? UNIX64_OPEN_APPEND : UNIX64_OPEN_TRUNC), 0, 0);
		}
		result = source < 0 ? source : call(UNIX64_SYS_DUP2, (uint64_t) source,
			(uint64_t) token->fd, 0, 0);
		if (result < 0) {
			complain("sh", token->text, token->type == DUPLICATE ? -9 : result);
			return 1;
		}
		if (token->type != DUPLICATE && source != token->fd) {
			(void) call(UNIX64_SYS_CLOSE, (uint64_t) source, 0, 0, 0);
		}
	}
	return 0;
}

/* Take in what WAITPID said about a process. */
static void note(int64_t pid, int32_t status)
{
	for (struct job *job = jobs; job < jobs + JOBS; job++) {
		for (int i = 0; i < job->count; i++) {
			if (job->pids[i] != pid) { continue; }
			if (status == UNIX64_WAIT_CONTINUED_STATUS) {
				job->stopped = 0;
			} else if ((status & 0xff) == 0x7f) {
				job->stopped = 1;
				job->status = 128 + (status >> 8);
			} else {
				job->pids[i] = 0;
				job->alive--;
				if (i == job->count - 1) {
					job->status = (status & 0x7f) != 0 ? 128 + (status & 0x7f) : status >> 8 & 0xff;
				}
			}
			return;
		}
	}
}

static void show(const struct job *job, const char *state)
{
	char text[21];

	(void) decimal(text, (uint64_t) (job - jobs + 1));
	(void) put(1, "[");
	(void) put(1, text);
	(void) put(1, "] ");
	(void) put(1, state);
	(void) put(1, "  ");
	(void) put(1, job->text);
	(void) put(1, "\n");
}

/* Let the job have the terminal until it ends or stops, then take back both the
 * terminal and its settings, whatever the job made of them.
 */
static void foreground(struct job *job)
{
	int64_t pid;
	int32_t status = 0;

	/* A key from before the job had the terminal was meant for it. */
	if (interrupted) {
		(void) call(UNIX64_SYS_KILL, (uint64_t) -job->group, (uint64_t) interrupted, 0, 0);
		interrupted = 0;
	}
	while (job->alive > 0 && !job->stopped) {
		pid = call(UNIX64_SYS_WAITPID, (uint64_t) -1, ADDRESS(&status), UNIX64_WAIT_UNTRACED, 0);
		if (pid > 0) { note(pid, status); }
		else if (pid != -4) { break; }
	}
	last_status = job->status;
	if (interactive) {
		(void) terminal(0, UNIX64_TTY_SETPGRP, (uint64_t) shell_group);
		(void) terminal(0, UNIX64_TTY_SETATTR, ADDRESS(&settings));
	}
	if (job->stopped) {
		(void) put(1, "\n");
		show(job, "멈춤");
		return;
	}
	if (interactive && job->status == 128 + UNIX64_SIGINT) { (void) put(1, "\n"); }
	job->count = 0;
}

/* Between commands: report background jobs that ended or stopped. */
static void collect(void)
{
	int64_t pid;
	int32_t status = 0;

	while ((pid = call(UNIX64_SYS_WAITPID, (uint64_t) -1, ADDRESS(&status), UNIX64_WAIT_NOHANG |
		UNIX64_WAIT_UNTRACED | UNIX64_WAIT_CONTINUED, 0)) > 0) {
		int stopped[JOBS];

		for (int i = 0; i < JOBS; i++) { stopped[i] = jobs[i].stopped; }
		note(pid, status);
		for (int i = 0; i < JOBS; i++) {
			if (interactive && jobs[i].count != 0 && jobs[i].stopped > stopped[i]) {
				show(&jobs[i], "멈춤");
			}
		}
	}
	for (struct job *job = jobs; job < jobs + JOBS; job++) {
		if (job->count == 0 || job->alive > 0) { continue; }
		if (interactive) { show(job, "끝남"); }
		job->count = 0;
	}
}

static struct job *find_job(const char *text)
{
	int64_t wanted = text != NULL ? number(text + (*text == '%')) : 0;

	for (int i = JOBS - 1; i >= 0; i--) {
		if (jobs[i].count != 0 && (text == NULL || wanted == i + 1)) { return &jobs[i]; }
	}
	(void) put(2, "sh: 그런 작업이 없습니다.\n");
	return NULL;
}

static int resume(const char *text, int in_front)
{
	struct job *job = find_job(text);

	if (job == NULL) { return 1; }
	(void) put(1, job->text);
	(void) put(1, "\n");
	if (in_front) { (void) terminal(0, UNIX64_TTY_SETPGRP, (uint64_t) job->group); }
	job->stopped = 0;
	(void) call(UNIX64_SYS_KILL, (uint64_t) -job->group, UNIX64_SIGCONT, 0, 0);
	if (!in_front) { return 0; }
	foreground(job);
	return last_status;
}

static void find_home(void)
{
	for (char **entry = environment; *entry != NULL; entry++) {
		const char *at = *entry, *name = "HOME=";

		while (*name != '\0' && *at == *name) { at++; name++; }
		if (*name != '\0') { continue; }
		if (*at == '/') {
			home = at;
			home_size = length(home);
			while (home_size > 1 && home[home_size - 1] == '/') { home_size--; }
		}
		break;
	}
}

static int change_directory(const char *command, const char *path)
{
	int64_t error;

	if (path == NULL) { path = home != NULL ? home : "/"; }
	error = call(UNIX64_SYS_CHDIR, ADDRESS(path), 0, 0, 0);
	if (error != 0) { complain(command, path, error); }
	return error != 0;
}

static int64_t put_directory(int prompt)
{
	static char path[4096];
	int64_t error = call(UNIX64_SYS_GETCWD, ADDRESS(path), sizeof(path), 0, 0);
	size_t i = 0;

	if (error < 0) { return error; }
	if (!prompt || !home) { return put(1, path); }
	while (i < home_size && path[i] == home[i]) { i++; }
	if (i != home_size || (i > 1 && path[i] && path[i] != '/')) { return put(1, path); }
	error = put(1, "~");
	if (error != 0 || !path[i]) { return error; }
	return put(1, home_size == 1 ? path : path + i);
}

/* Leaving, a stopped job would never be heard of again. A forked stage has only
 * a copy of the table.
 */
static void __attribute__((noreturn)) leave(int status)
{
	for (struct job *job = jobs; job < jobs + JOBS; job++) {
		if (!interactive || job->count == 0 || !job->stopped) { continue; }
		(void) call(UNIX64_SYS_KILL, (uint64_t) -job->group, UNIX64_SIGHUP, 0, 0);
		(void) call(UNIX64_SYS_KILL, (uint64_t) -job->group, UNIX64_SIGCONT, 0, 0);
	}
	quit(status);
}

/* Returns the status, or -1 when argv names no builtin. */
static int builtin(char **argv)
{
	int64_t error = 0, status;

	if (named_as(argv[0], "cd", "이동")) { return change_directory(argv[0], argv[1]); }
	if (named_as(argv[0], "exit", "종료")) {
		status = argv[1] != NULL ? number(argv[1]) : last_status;
		leave(status < 0 ? 2 : (int) (status & 0xff));
	}
	if (named_as(argv[0], "fg", "앞으로")) { return interactive ? resume(argv[1], 1) : 1; }
	if (named_as(argv[0], "bg", "뒤로")) { return interactive ? resume(argv[1], 0) : 1; }
	if (named_as(argv[0], "jobs", "작업")) {
		for (struct job *job = jobs; job < jobs + JOBS; job++) {
			if (job->count != 0) { show(job, job->stopped ? "멈춤" : "실행 중"); }
		}
		return 0;
	}
	if (named_as(argv[0], "pwd", "위치")) {
		error = put_directory(0);
		if (error == 0) { error = put(1, "\n"); }
	} else if (named_as(argv[0], "echo", "출력")) {
		int newline = argv[1] == NULL || !equal(argv[1], "-n");

		for (int i = newline ? 1 : 2; argv[i] != NULL && error == 0; i++) {
			error = put(1, argv[i]);
			if (error == 0 && argv[i + 1] != NULL) { error = put(1, " "); }
		}
		if (error == 0 && newline) { error = put(1, "\n"); }
	} else if (named_as(argv[0], "help", "도움말")) {
		error = put(1, "내장: 이동(cd) 위치(pwd) 출력(echo) 작업(jobs)\n"
			"      앞으로(fg) 뒤로(bg) 종료(exit) 도움말(help)\n"
			"도구: 목록(ls) 읽기(cat) 세기(wc) 대기(sleep)\n"
			"      실행(run) 새폴더(mkdir) 폴더삭제(rmdir) 삭제(rm)\n"
			"시스템: 새창(new) 시스템종료(shutdown) 메모리(mem) 태스크(tasks) 지우기(clear)\n"
			"계정: 로그인(login) 사용자전환(su) 비밀번호(passwd) 사용자정보(id)\n"
			"문법: a | b  a > 파일  a >> 파일  a < 파일  2>&1  a && b  a || b  a ; b  a &\n"
			"키: Ctrl-C 중단  Ctrl-Z 멈춤  Ctrl-D 끝\n");
	} else { return -1; }
	if (error != 0) { complain("sh", argv[0], error); }
	return error != 0;
}

/* Keep Ctrl-C and Ctrl-Z pending, so that none is lost while a job starts. */
static void hold_keys(int hold)
{
	(void) call(UNIX64_SYS_SIGMASK, hold ? UNIX64_SIG_BLOCK : UNIX64_SIG_UNBLOCK,
		1U << (UNIX64_SIGINT - 1) | 1U << (UNIX64_SIGTSTP - 1), 0, 0);
}

/* A forked stage: takes its place in the job, sets up descriptors, and runs. The
 * gate, a pipe, ends once the shell has given the job the terminal: only the
 * shell does, or a slow stage could take it from whoever has it by then.
 */
static void __attribute__((noreturn)) run_stage(struct stage *stage, int64_t group,
	const int32_t *gate, int input, int output)
{
	static const unsigned int signals[] = {UNIX64_SIGINT, UNIX64_SIGQUIT, UNIX64_SIGTSTP,
		UNIX64_SIGTTIN, UNIX64_SIGTTOU};
	static char path[2 * LINE_SIZE + 8] = "/bin/";
	const char *program = stage->argv[0];
	int status;
	int64_t error;
	char byte;

	if (interactive) {
		(void) call(UNIX64_SYS_CLOSE, (uint64_t) gate[1], 0, 0, 0);
		(void) call(UNIX64_SYS_SETPGID, 0, (uint64_t) group, 0, 0);
		for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++) {
			handle(signals[i], UNIX64_SIG_DFL);
		}
		(void) call(UNIX64_SYS_READ, (uint64_t) gate[0], ADDRESS(&byte), 1, 0);
		(void) call(UNIX64_SYS_CLOSE, (uint64_t) gate[0], 0, 0, 0);
		hold_keys(0);
	}
	interactive = 0;
	if (input >= 0) {
		(void) call(UNIX64_SYS_DUP2, (uint64_t) input, 0, 0, 0);
		(void) call(UNIX64_SYS_CLOSE, (uint64_t) input, 0, 0, 0);
	}
	if (output >= 0) {
		(void) call(UNIX64_SYS_DUP2, (uint64_t) output, 1, 0, 0);
		(void) call(UNIX64_SYS_CLOSE, (uint64_t) output, 0, 0, 0);
	}
	if (redirect(stage) != 0) { quit(1); }
	status = builtin(stage->argv);
	if (status >= 0) { quit(status); }
	/* NOTE: PATH is fixed until there are variables to change it. */
	if (!is_one_of('/', program)) {
		if (length(program) >= sizeof(path) - 5) {
			complain("sh", program, -7);
			quit(126);
		}
		memcpy(path + 5, program, length(program) + 1);
		program = path;
	}
	error = call(UNIX64_SYS_EXECVE, ADDRESS(program), ADDRESS(stage->argv),
		ADDRESS(environment), 0);
	if (error == -2 && program == path) {
		(void) put(2, "sh: ");
		(void) put(2, stage->argv[0]);
		(void) put(2, ": 명령을 찾을 수 없습니다\n");
	} else { complain("sh", stage->argv[0], error); }
	quit(error == -2 ? 127 : 126);
}

static void run_pipeline(struct token *tokens, int count, const char *text, size_t size,
	int in_front)
{
	struct job *job = jobs;
	int used = parse(tokens, count), input = -1;
	int32_t gate[2] = {-1, -1};
	int64_t error = 0;

	if (used < 0) { return; }
	/* Only a plain builtin may change the shell itself. */
	if (used == 1 && in_front && stages[0].redirect_count == 0) {
		int status = builtin(stages[0].argv);

		if (status >= 0) {
			last_status = status;
			return;
		}
	}
	while (job < jobs + JOBS && job->count != 0) { job++; }
	if (job == jobs + JOBS) {
		(void) syntax("작업이 너무 많습니다");
		return;
	}
	*job = (struct job) {.status = 1};
	if (size > sizeof(job->text) - 1) {
		size = sizeof(job->text) - 1;
		/* Not in the middle of a character. */
		while (size > 0 && (text[size] & 0xc0) == 0x80) { size--; }
	}
	memcpy(job->text, text, size);
	if (interactive) {
		error = call(UNIX64_SYS_PIPE, ADDRESS(gate), UNIX64_PIPE_CLOEXEC, 0, 0);
		hold_keys(1);
	}
	for (int i = 0; i < used && error == 0; i++) {
		int32_t ends[2] = {-1, -1};
		int64_t pid;

		if (i + 1 < used) {
			error = call(UNIX64_SYS_PIPE, ADDRESS(ends), UNIX64_PIPE_CLOEXEC, 0, 0);
		}
		if (error == 0) {
			pid = call(UNIX64_SYS_FORK, 0, 0, 0, 0);
			if (pid == 0) {
				if (ends[0] >= 0) { (void) call(UNIX64_SYS_CLOSE, (uint64_t) ends[0], 0, 0, 0); }
				run_stage(&stages[i], job->group, gate, input, ends[1]);
			}
			if (pid > 0) {
				if (job->group == 0) { job->group = pid; }
				/* Both sides do this, so neither has to be first. */
				if (interactive) {
					(void) call(UNIX64_SYS_SETPGID, (uint64_t) pid, (uint64_t) job->group, 0, 0);
				}
				job->pids[job->count++] = pid;
				job->alive++;
			} else { error = pid; }
		}
		if (input >= 0) { (void) call(UNIX64_SYS_CLOSE, (uint64_t) input, 0, 0, 0); }
		if (ends[1] >= 0) { (void) call(UNIX64_SYS_CLOSE, (uint64_t) ends[1], 0, 0, 0); }
		input = ends[0];
	}
	if (interactive) {
		if (in_front && job->count != 0) {
			(void) terminal(0, UNIX64_TTY_SETPGRP, (uint64_t) job->group);
		}
		for (int i = 0; i < 2 && gate[i] >= 0; i++) {
			(void) call(UNIX64_SYS_CLOSE, (uint64_t) gate[i], 0, 0, 0);
		}
		hold_keys(0);
	}
	if (error != 0) {
		/* What did start sees its pipe closed and ends. */
		if (input >= 0) { (void) call(UNIX64_SYS_CLOSE, (uint64_t) input, 0, 0, 0); }
		complain("sh", "fork", error);
	}
	if (in_front) {
		if (job->count != 0) { foreground(job); }
		if (error != 0) { last_status = 1; }
		return;
	}
	last_status = error != 0;
	if (interactive && job->count != 0) { show(job, "실행 중"); }
}

static void run_line(const char *line)
{
	struct token tokens[WORDS];
	int skip = 0;

	for (;;) {
		const char *start = line;
		int count = split(&line, tokens);
		char end = count > 0 ? tokens[count - 1].type : '\0';
		size_t size = (size_t) (line - start);

		if (count <= 0) { return; }
		if (is_one_of(end, ";&AO")) {
			count--;
			size -= end == AND || end == OR ? 2 : 1;
		}
		while (size > 0 && *start == ' ') { start++; size--; }
		while (size > 0 && start[size - 1] == ' ') { size--; }
		if (!skip) { run_pipeline(tokens, count, start, size, end != '&'); }
		/* Ctrl-C is for the whole line. */
		if (interactive && last_status == 128 + UNIX64_SIGINT) { return; }
		skip = end == AND ? last_status != 0 : end == OR ? last_status == 0 : 0;
	}
}

/* One line without its end. Returns 0 at the end of input. A byte at a time, as
 * the commands share this input. Ctrl-C or Ctrl-Z gives an empty line.
 */
static int read_line(char *line)
{
	size_t size = 0;
	int64_t count;
	char byte;

	interrupted = 0;
	while ((count = call(UNIX64_SYS_READ, 0, ADDRESS(&byte), 1, 0)) == 1 && byte != '\n') {
		if (size < LINE_SIZE) { line[size] = byte; }
		size++;
	}
	if (count == -4) {
		(void) put(1, "\n");
		size = 0;
	} else if (count <= 0 && size == 0) { return 0; }
	if (size >= LINE_SIZE) {
		(void) syntax("줄이 너무 깁니다");
		size = 0;
	}
	line[size] = '\0';
	return 1;
}

static void interrupt(int signal) { interrupted = signal; }

int main(int argc, char **argv, char **envp)
{
	static char line[LINE_SIZE];

	environment = envp;
	find_home();
	if (argc == 3 && equal(argv[1], "-c")) {
		if (length(argv[2]) >= LINE_SIZE) { return syntax("줄이 너무 깁니다") != 0; }
		run_line(argv[2]);
		return last_status;
	}
	if (argc > 1) {
		(void) put(2, "사용법: sh [-c 명령]\n");
		return 2;
	}
	interactive = terminal(0, UNIX64_TTY_GETATTR, ADDRESS(&settings)) == 0;
	if (interactive) {
		/* Started in the background, wait to be let in front. */
		while (terminal(0, UNIX64_TTY_GETPGRP, 0) != call(UNIX64_SYS_GETPGID, 0, 0, 0, 0)) {
			(void) call(UNIX64_SYS_KILL, 0, UNIX64_SIGTTIN, 0, 0);
		}
		handle(UNIX64_SIGINT, (uintptr_t) interrupt);
		handle(UNIX64_SIGTSTP, (uintptr_t) interrupt);
		handle(UNIX64_SIGQUIT, UNIX64_SIG_IGN);
		handle(UNIX64_SIGTTIN, UNIX64_SIG_IGN);
		handle(UNIX64_SIGTTOU, UNIX64_SIG_IGN);
		(void) call(UNIX64_SYS_SETPGID, 0, 0, 0, 0);
		shell_group = call(UNIX64_SYS_GETPGID, 0, 0, 0, 0);
		(void) terminal(0, UNIX64_TTY_SETPGRP, (uint64_t) shell_group);
		(void) put(1, "머꼬 UNIX 셸입니다. help로 도움말, exit로 나갑니다.\n");
	}
	for (;;) {
		collect();
		if (interactive) {
			(void) put_directory(1);
			(void) put(1, " $ ");
		}
		if (!read_line(line)) { break; }
		run_line(line);
	}
	if (interactive) { (void) put(1, "\n"); }
	leave(last_status);
}
