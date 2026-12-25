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
            console.paths()
            console.streams()
            console.lines()
            console.leave()
            console.shutdown("shutdown")


if __name__ == "__main__":
    main()
