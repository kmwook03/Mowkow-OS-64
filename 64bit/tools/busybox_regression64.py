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
            console.lines()
            console.leave()
            console.shutdown("shutdown")


if __name__ == "__main__":
    main()
