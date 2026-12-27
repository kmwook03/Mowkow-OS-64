/* Single-process entry for the selected BusyBox applets. */
#include "libbb.h"

int cat_main(int argc, char **argv);
int wc_main(int argc, char **argv);
int mkdir_main(int argc, char **argv);
int rm_main(int argc, char **argv);
int ln_main(int argc, char **argv);
int id_main(int argc, char **argv);
int chmod_main(int argc, char **argv);
int chown_main(int argc, char **argv);
int cp_main(int argc, char **argv);
int mv_main(int argc, char **argv);
int ls_main(int argc, char **argv);
int grep_main(int argc, char **argv);
int sed_main(int argc, char **argv);
int ash_main(int argc, char **argv);
int head_main(int argc, char **argv);
int tail_main(int argc, char **argv);

struct applet64 {
	const char *name;
	const char *korean;
	const char *usage;
	int (*run)(int argc, char **argv);
};

static const struct applet64 commands[] = {
	{ "cat", "읽기", "[-u] [파일...]", cat_main },
	{ "wc", "세기", "[-lwmcL] [파일...]", wc_main },
	{ "mkdir", "새폴더", "[-p] [-m 권한] 폴더...", mkdir_main },
	{ "rm", "삭제", "[-fiRr] 파일...", rm_main },
	{ "ln", "연결", "[-vT] 원본 [대상]", ln_main },
	{ "id", "사용자정보", "[-ugG] [-nr] [사용자]", id_main },
	{ "chmod", "권한변경", "[-R] 권한 파일...", chmod_main },
	{ "chown", "소유자변경", "[-Rh] 사용자[:그룹] 파일...", chown_main },
	{ "cp", "복사", "[-Rfin] 원본... 대상", cp_main },
	{ "mv", "옮기기", "[-fin] 원본... 대상", mv_main },
	{ "ls", "목록", "[-1al] [경로...]", ls_main },
	{ "grep", "검색", "[-inrv] 패턴 [파일...]", grep_main },
	{ "sed", "치환", "[-n] 식 [파일...]", sed_main },
	{ "ash", "셸", "[-c 명령] [스크립트]", ash_main },
	{ "sh", "명령셸", "[-c 명령] [스크립트]", ash_main },
	{ "head", "앞줄", "[-qv] [-n 줄수 | -c 바이트수] [파일...]", head_main },
	{ "tail", "뒷줄", "[-f] [-n 줄수 | -c 바이트수] [파일...]", tail_main },
};

const char *applet_name;
static const char *usage64;

/* libbb's getopt32 counts its argv independently of the entry argc. */
unsigned FAST_FUNC string_array_len(char **argv)
{
	unsigned count = 0;

	while (argv[count]) { count++; }
	return count;
}

void FAST_FUNC bb_show_usage(void)
{
	fprintf(stderr, "사용법: %s %s\n", applet_name, usage64);
	exit(1);
}

int main(int argc, char **argv)
{
	if (argc < 1) { return 1; }
	const char *slash = strrchr(argv[0], '/');

	applet_name = slash ? slash + 1 : argv[0];
	opterr = 0;
	for (size_t i = 0; i < ARRAY_SIZE(commands); i++) {
		const struct applet64 *cmd = &commands[i];

		if (strcmp(applet_name, cmd->name) && strcmp(applet_name, cmd->korean)) {
			continue;
		}
		usage64 = cmd->usage;
		if (argc == 2 && !strcmp(argv[1], "--help")) {
			printf("사용법: %s %s\n", applet_name, usage64);
			return 0;
		}
		return cmd->run(argc, argv);
	}
	fprintf(stderr, "%s: 지원하지 않는 명령입니다\n", applet_name);
	return 1;
}
