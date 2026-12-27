#!/usr/bin/env python3
"""Run the mlibc editor through the shell on disposable disks."""
from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import tempfile

import mkfat32_64
from ext2_regression64 import FaultConsole
from shell_regression64 import ShellConsole


class EditorConsole(ShellConsole, FaultConsole):
    def edit(self) -> None:
        self.expect("출력 처음 > 글", "")
        self.expect("nano < 글", "표준 입력이 터미널이 아닙니다\n")
        start = self.begin("나노 글")
        self.wait_seen(start, "1줄 읽음", 15)
        self.wait_seen(start, "^X 종료", 15)
        self.type("한글")
        self.press("left")
        self.type("가")
        self.press("right")
        start = self.press("ctrl-s")
        self.wait_seen(start, "1줄 저장됨", 15)
        for _ in range(2):
            self.wait_seen(self.press("f12"), "^X 종료", 15)
        self.ready(self.press("ctrl-x"), "nano exit")
        self.expect("읽기 글", "한가글처음\n")
        start = self.begin("nano 새글")
        self.wait_seen(start, "새 파일", 15)
        self.type("둘째")
        self.wait_seen(self.press("ctrl-s"), "1줄 저장됨", 15)
        self.ready(self.press("ctrl-x"), "new file")
        self.expect("cat 새글", "둘째\n")
        self.expect("echo 복구", "복구\n")
        print("nano: Hangul, existing and new files, resize and shell recovery: PASS")

    def fail_save(self) -> None:
        start = self.begin("nano 글")
        self.wait_seen(start, "1줄 읽음", 15)
        self.type("abc")
        self.wait_seen(start, "수정됨", 15)
        self.inject("flush")
        start = self.press("ctrl-s")
        self.wait_seen(start, "글 저장 오류: 입출력 오류입니다", 15)
        self.wait_seen(self.press("ctrl-x"), "변경한 내용을 저장할까요?", 15)
        self.ready(self.press("n"), "discard after failed save")
        self.expect("echo 복구", "복구\n")
        print("nano: failed sync, modified buffer and terminal recovery: PASS")


def run(source: Path, ahci: bool, log: str) -> None:
    with tempfile.TemporaryDirectory(prefix="unix-nano-") as directory:
        image = Path(directory) / "disk.img"
        shutil.copyfile(source, image)
        with EditorConsole(str(image), ahci, log) as console:
            console.enter()
            console.edit()
            console.leave()
            console.shutdown("shutdown")
        expected = {"/home/글": "한가글처음\n".encode(), "/home/새글": "둘째\n".encode()}
        if mkfat32_64.verify_ext2(image, "clean", tuple(expected)) != expected:
            raise AssertionError("saved editor bytes differ on disk")
        with EditorConsole(str(image), ahci, log + "-fault") as console:
            console.enter()
            console.fail_save()


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--log", required=True)
    parser.add_argument("--ahci", action="store_true")
    args = parser.parse_args()
    run(args.image, args.ahci, args.log)


if __name__ == "__main__":
    main()
