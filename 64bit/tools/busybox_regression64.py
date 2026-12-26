#!/usr/bin/env python3
"""Exercise installed BusyBox programs on a private copy of the UNIX disk."""
from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import tempfile

from shell_regression64 import ShellConsole
from shutdown_regression64 import ShutdownConsole


class BusyBoxConsole(ShellConsole, ShutdownConsole):
    def scripts(self) -> None:
        self.expect("새폴더 자료 ; 이동 자료 ; 위치", "/home/자료\n", "~/자료")
        self.expect("출력 하나 > 글 ; 출력 둘 >> 글 ; 복사 글 둘 ; 옮기기 둘 셋", "")
        self.expect("목록 -1", "글\n셋\n")
        self.expect("ls -1 | grep 글 ; 검색 하나 셋 | 치환 s/하나/한글/", "글\n한글\n")
        self.expect("cp 글 글 ; echo $?", "cp: '글'와(과) '글'은(는) 같은 파일입니다\n1\n")
        self.expect("mv 셋 둘 && sed -n 2p 둘", "둘\n")
        self.expect("출력 'for i in 하나 둘 ; do 출력 $i ; done | 세기' > ~/시험", "")
        self.expect("출력 '종료 7' >> ~/시험 ; 셸 ~/시험 ; 출력 $?", "2 2 11\n7\n")
        self.expect("sh -c 'x=3 ; echo $((x+2))' ; ash -c '위치'", "5\n/home/자료\n")
        self.expect("mkdir /home2 ; 이동 /home2", "", "/home2")
        self.expect("출력 ~ '~/글' ~user ; 이동 ~", "/home ~/글 ~user\n", "~")
        self.expect("rm -r 자료 시험 ; rmdir /home2", "")
        self.expect("없는명령 ; 출력 $?", "sh: 없는명령: 명령을 찾을 수 없습니다\n127\n")
        print("ash: scripts, expansion, Korean paths, cp/mv/ls/grep/sed: PASS")

    def job_control(self) -> None:
        self.begin("sleep 100 | cat")
        self.wait_seen(self.press("ctrl-z", 3), "멈춤", 15)
        output = self.ready(self.begin("작업"), "stopped pipeline")
        if "멈춤" not in output or "sleep 100" not in output:
            raise AssertionError(output)
        self.ready(self.begin("뒤로"), "bg")
        if "실행 중" not in self.ready(self.begin("jobs"), "running pipeline"):
            raise AssertionError("background job missing")
        self.wait_seen(self.begin("앞으로"), "sleep 100", 10)
        self.ready(self.press("ctrl-c"), "interrupt after fg")
        self.expect("출력 $? ; 작업", "130\n")
        print("ash: Ctrl-Z, jobs, bg, fg, Ctrl-C and foreground recovery: PASS")

    def permissions(self) -> None:
        self.expect("id", "uid=0(root) gid=0(root) groups=0(root)\n")
        self.expect("사용자정보 -u user ; id -Gn user", "1000\nuser\n")
        self.expect("출력 비밀 > 비밀 ; 권한변경 600 비밀 ; 출력 $?", "0\n")
        self.expect("mkdir 공개 ; echo 내용 > 공개/글 ; chown -R user:user 공개", "")
        self.expect("소유자변경 없음 공개 ; 출력 $?", "소유자변경: 알 수 없는 사용자 없음\n1\n")
        self.expect("su user", "머꼬 UNIX 셸입니다. help로 도움말, exit로 나갑니다.\n")
        self.expect("id -un ; 읽기 /home/비밀 ; 출력 $?",
                    "user\n읽기: /home/비밀: 접근 권한이 없습니다\n1\n")
        self.expect("chmod 777 /home/비밀 ; echo $?",
                    "chmod: /home/비밀: 허용되지 않은 작업입니다\n1\n")
        self.expect("권한변경 u+w /home/공개/글 && 출력 변경 > /home/공개/글", "")
        self.expect("exit", "")
        self.expect("읽기 공개/글 ; rm -r 공개 비밀", "변경\n")
        print("BusyBox id/chown/chmod: recursive ownership, access and denied changes: PASS")

    def paths(self) -> None:
        self.expect("새폴더 -p -m 700 자료/안 ; 출력 $?", "0\n")
        self.expect("mkdir -p 자료/안 && 출력 원본 > 자료/안/글", "")
        self.expect("연결 자료/안/글 이름 ; 출력 추가 >> 이름 ; 읽기 자료/안/글", "원본\n추가\n")
        self.expect("ln -sf 이름 자료/안/글 ; 출력 $?", "ln: 심볼릭 링크는 지원하지 않습니다\n1\n")
        self.expect("삭제 이름 ; 읽기 자료/안/글", "원본\n추가\n")
        self.expect("ln 자료/안/글 자료 && rm 자료/안/글 ; cat 자료/글", "원본\n추가\n")
        self.expect("rm -r 자료 ; 출력 $? ; rm -f 없음 ; 출력 $?", "0\n0\n")
        self.expect("mkdir -m 888 폴더 ; 출력 $?", "mkdir: 잘못된 권한 '888'\n1\n")
        self.expect("삭제 -r . ; 출력 $?", "삭제: . 또는 .. 폴더는 삭제할 수 없습니다\n1\n")
        print("BusyBox mkdir/ln/rm: nested directories, hard links and failed options: PASS")

    def streams(self) -> None:
        self.expect("echo 하나 둘 | cat | 읽기 | 세기", "1 2 11\n")
        self.expect("출력 한글 > 문서 ; 읽기 문서", "한글\n")
        self.expect("세기 문서", "1 1 7\n")
        self.expect("wc 문서 문서", "2 2 14\n")
        self.expect("wc -lwmcL 문서", "1 1 3 7 4\n")
        self.expect("읽기 문서 | head -c 2 | wc -mcL", "2 2 2\n")
        self.expect("cat none && echo no ; echo $?", "cat: none: 그런 파일이나 디렉터리가 없습니다\n1\n")
        self.expect("cat none 2>&1 | wc", "1 6 60\n")
        self.expect("cat 문서 -x", "한글\ncat: -x: 그런 파일이나 디렉터리가 없습니다\n")
        print("BusyBox cat/wc: Hangul words, display cells, incomplete UTF-8 and errors: PASS")

    def lines(self) -> None:
        self.expect("출력 하나 > 글 ; 출력 둘 >> 글 ; 출력 셋 >> 글", "")
        self.expect("head -n 2 글", "하나\n둘\n")
        self.expect("tail -n 2 글", "둘\n셋\n")
        self.expect("읽기 글 | 앞줄 -n 2 | 뒷줄 -n 1", "둘\n")
        self.expect("/bin/앞줄 -c 6 < 글 > 앞 ; 읽기 앞", "하나")
        self.expect("/bin/뒷줄 -c 4 글", "셋\n")
        self.expect("tail -n +2 글", "둘\n셋\n")
        self.expect("head -n 0 글 ; 출력 $?", "0\n")
        self.expect("앞줄 없음 ; 출력 $?", "앞줄: 없음: 그런 파일이나 디렉터리가 없습니다\n1\n")
        self.expect("뒷줄 -n x 글 ; 출력 $?", "뒷줄: 잘못된 숫자 'x'\n1\n")
        self.expect("tail -c 4294967295 글 ; 출력 $?", "tail: 개수가 너무 큽니다: 4294967295\n1\n")
        self.expect("head -z", "사용법: head [-qv] [-n 줄수 | -c 바이트수] [파일...]\n")
        print("BusyBox head/tail: Hangul, files, counts, pipes, errors and exit status: PASS")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--log", required=True)
    parser.add_argument("--ahci", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="unix-busybox-") as directory:
        image = Path(directory) / "disk.img"
        shutil.copyfile(args.image, image)
        with BusyBoxConsole(str(image), args.ahci, args.log) as console:
            console.enter()
            console.scripts()
            console.job_control()
            console.permissions()
            console.paths()
            console.streams()
            console.lines()
            console.leave()
            console.shutdown("shutdown")


if __name__ == "__main__":
    main()
