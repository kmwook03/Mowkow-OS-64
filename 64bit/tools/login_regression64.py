#!/usr/bin/env python3
"""Exercise the production login path without a v0 launcher."""
from __future__ import annotations

import argparse
from pathlib import Path
import re
import shutil
import tempfile

from shell_regression64 import ShellConsole
from shutdown_regression64 import ShutdownConsole


class LoginConsole(ShellConsole, ShutdownConsole):
    boot_prompt = "~ $ "

    def sessions(self) -> None:
        notices = ("머꼬 OS x86_64 콘솔\n"
                   "한글 입력이 기본입니다. Shift+Space로 영어 입력으로 전환합니다.\n")
        if notices + self.boot_prompt not in self.text():
            raise AssertionError("expected two console notices followed by the prompt")
        if "\n> " in self.text():
            raise AssertionError("legacy prompt before login")
        self.expect("위치", "/home\n")
        for command, pattern in (("메모리", r"여유 메모리: [1-9][0-9]* KiB\n"),
                                 ("tasks", r"태스크 수: [1-9][0-9]*\n")):
            output = self.ready(self.begin(command), command)
            if not re.fullmatch(pattern, output):
                raise AssertionError(output)
        self.expect("사용자전환 user", "")
        self.expect("시스템종료 ; 출력 $?", "시스템종료: 실행 실패: 허용되지 않습니다\n1\n")
        self.expect("종료", "")
        self.expect("실행 /bin/py -c 'print(21*2)'", "42\n")
        self.expect("run sh -c 'exit 6' ; 출력 $?", "6\n")
        self.press("f12")
        self.modes = [self.hangul, True]
        for command in ("새창", "new"):
            before = self.begin(command)
            self.modes[0] = self.hangul
            # Both the parent and the new shell print a prompt on the serial port.
            self.wait_seen(before, self.boot_prompt * 2, 20)
            self.ready(before, command)
            self.hangul = True
            self.expect("출력 한글", "한글\n")
            self.wait_seen(self.begin("종료"), "콘솔을 닫습니다.", 20)
            self.focus(0)
            self.expect("pwd", "/home\n")
        self.set_password("root", "apple", "apple", "비밀번호를 바꿨습니다.")
        before = self.answer(self.begin("exit"), "사용자: ", "root")
        before = self.answer(before, "비밀번호: ", "apple")
        self.ready(before, "reauthentication")
        if "apple" in self.text():
            raise AssertionError("password echoed")
        self.expect("출력 재시작", "재시작\n")
        print("UNIX boot, shutdown permissions, window reuse and login: PASS")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--log", required=True)
    parser.add_argument("--ahci", action="store_true")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="unix-login-") as directory:
        image = Path(directory) / "disk.img"
        shutil.copyfile(args.image, image)
        with LoginConsole(str(image), args.ahci, args.log) as console:
            console.sessions()
            console.shutdown("시스템종료")

        # A damaged root must stop retrying, even if init itself still starts.
        shutil.copyfile(args.image, image)
        with LoginConsole(str(image), args.ahci, args.log + "-missing") as console:
            console.expect("삭제 /bin/login", "")
            before = console.begin("종료")
            console.wait_seen(before, "로그인 시작 실패", 20)
            if console.text()[before:].count("/bin/login") != 3:
                raise AssertionError(console.text()[before:])
            print("Missing login: bounded retries PASS")


if __name__ == "__main__":
    main()
