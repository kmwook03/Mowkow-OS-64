#!/usr/bin/env python3
"""The bundled init, shell and tools in a console window, typed at like a user."""
from __future__ import annotations

import argparse
import tempfile
import time
from pathlib import Path

import mkfat32_64 as layout
from ext2_regression64 import build_image
from process_regression64 import ProcessConsole

ROOT = Path(__file__).resolve().parents[2]


class ShellConsole(ProcessConsole):
    cwd = "/home"

    def enter(self) -> None:
        before = len(self.text())
        self.type("sh")
        self._send(["ret"])
        self.wait_seen(before, "/home $ ", 20)
        self.cwd = "/home"
        # The terminal keeps the console's language.

    def ready(self, before: int, what: str) -> str:
        """Wait for the prompt after all other output."""
        prompt = f"{self.cwd} $ "
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline:
            self._check_alive()
            text = self.text()[before:]
            if text.endswith(prompt):
                if "EXCEPTION" in text:
                    raise AssertionError(f"{what}: {text!r}")
                return text[:-len(prompt)]
            time.sleep(0.05)
        raise TimeoutError(f"{what}: {self.text()[before:]!r}; see {self.log_path}")

    def begin(self, command: str) -> int:
        before = len(self.text())
        self.type(command)
        self._send(["ret"])
        self.wait_seen(before, "\n", 10)
        return before + self.text()[before:].index("\n") + 1

    def expect(self, command: str, wanted: str) -> None:
        output = self.ready(self.begin(command), command)
        if output != wanted:
            raise AssertionError(f"{command}: {output!r}, want {wanted!r}; see {self.log_path}")

    def press(self, key: str, delay: float = 0.3) -> int:
        time.sleep(delay)
        before = len(self.text())
        self._send(key.split("-"))
        return before

    def commands(self) -> None:
        self.expect("pwd", "/home\n")
        self.expect("echo 'a  b' \"c\"d e", "a  b cd e\n")
        self.expect("echo 하나 둘 | cat | cat | wc", "1 2 11\n")
        self.expect("cat hangul.txt | cat | cat | cat | cat | cat | cat | wc", "4000 8000 68000\n")
        self.expect("nothere", "sh: nothere: 명령을 찾을 수 없습니다\n")
        self.expect("echo $?", "127\n")
        self.expect("nothere 2> err ; wc err ; echo $?", "1 6 47\n0\n")
        self.expect("cat < none", "sh: none: 그런 파일이나 디렉터리가 없습니다\n")
        self.expect("cat none && echo no ; echo $?", "cat: none: 그런 파일이나 디렉터리가 없습니다\n1\n")
        self.expect("cat none 2>&1 | wc", "1 6 60\n")
        self.expect("echo 1 > n && echo 2 >> n && cat < n | cat n -x",
                    "1\n2\ncat: -x: 그런 파일이나 디렉터리가 없습니다\n")
        self.expect("echo |", "sh: 명령이 없습니다\n")
        self.expect("echo \"a", "sh: 따옴표가 닫히지 않았습니다\n")
        self.expect("sh -c 'exit 7' ; echo $?", "7\n")

    def directories(self) -> None:
        self.expect("mkdir 새폴더 ; cd none", "cd: none: 그런 파일이나 디렉터리가 없습니다\n")
        self.cwd = "/home/새폴더"
        self.expect("cd 새폴더", "")
        self.expect("echo 안녕 > 글.txt ; cat /home/새폴더/글.txt", "안녕\n")
        self.cwd = "/home"
        self.expect("cd ..", "")
        self.expect("rm 새폴더/글.txt && rmdir 새폴더 ; cat 새폴더/글.txt 2>/dev/null ; echo $?", "1\n")
        self.cwd = "/tmp"
        self.expect("cd /tmp", "")
        self.expect("cat /home/n > copy && wc copy", "2 2 4\n")
        self.cwd = "/home"
        self.expect("cd", "")

    def interrupts(self) -> None:
        """Ctrl-C on a read, on a pipe and at the prompt; Ctrl-Z, fg, bg, jobs."""
        for command in ("cat", "sleep 100 | cat | wc", "cat | sleep 100"):
            self.begin(command)
            before = self.press("ctrl-c")
            if self.ready(before, command) != "^C\n":
                raise AssertionError(f"Ctrl-C on {command}")
            self.expect("echo $?", "130\n")
        self.type("echo no")
        before = self.press("ctrl-c")
        self.ready(before, "Ctrl-C at the prompt")
        self.expect("echo 1", "1\n")
        self.begin("cat | cat")
        before = self.press("ctrl-z")
        self.ready(before, "Ctrl-Z")
        if "[1] 멈춤  cat | cat\n" not in self.text()[before:]:
            raise AssertionError("no notice of the stop")
        self.expect("echo $?", "148\n")
        self.expect("sleep 100 &", "[2] 실행 중  sleep 100\n")
        self.expect("jobs", "[1] 멈춤  cat | cat\n[2] 실행 중  sleep 100\n")
        before = self.begin("fg 1")
        self.wait_seen(before, "cat | cat\n", 10)
        self.type("again")
        self._send(["ret"])
        self.wait_seen(before, "again\nagain\n", 10)
        before = self.press("ctrl-d")
        self.ready(before, "end of file after fg")
        before = self.begin("fg")
        self.wait_seen(before, "sleep 100\n", 10)
        self.ready(self.press("ctrl-z"), "stopping it again")
        self.expect("bg %2", "sleep 100\n")
        self.begin("fg")
        self.ready(self.press("ctrl-c"), "ending it")
        self.expect("jobs", "")
        # A background reader is stopped rather than let at the keyboard.
        before = self.begin("cat &")
        self.ready(before, "a background reader")
        time.sleep(0.3)
        self.ready(self.begin("echo 2"), "after it")
        if self.text()[before:].count("[1] 멈춤  cat\n") != 1:
            raise AssertionError("a background reader was not stopped")
        self.begin("fg")
        self.ready(self.press("ctrl-c"), "ending the reader")

    def hasty(self) -> None:
        """Keys that arrive while the job is still being started."""
        for delay in (0, 0.02, 0.05, 0.1) * 2:
            self.begin("sleep 100 | cat | cat")
            self.ready(self.press("ctrl-c", delay), f"Ctrl-C after {delay}")
            self.begin("cat | cat")
            self.ready(self.press("ctrl-z", delay), f"Ctrl-Z after {delay}")
            self.begin("fg")
            self.ready(self.press("ctrl-c", delay), f"Ctrl-C on fg after {delay}")
        self.expect("jobs", "")

    def recovery(self) -> None:
        """A program that leaves the terminal raw and red, and a new size."""
        before = self.begin("/boot/ioprobe raw")
        self.wait_seen(before, "tty: RAW\n", 10)
        self._send(["q"])
        self.ready(before, "raw program")
        self.expect("echo $?", "0\n")
        before = self.begin("/boot/ioprobe size")
        self.wait_seen(before, "tty: SIZE\n", 10)
        self.press("f12")
        self.ready(before, "resized program")
        before = self.press("f12")
        self._send(["ret"])
        self.ready(before, "resized prompt")
        self.expect("echo 3", "3\n")

    def pseudoterminal(self) -> None:
        """A second shell on a pseudoterminal, run by a program here."""
        before = self.begin("/boot/ioprobe pseudo")
        # Its prompts look like the ones here.
        self.wait_seen(before, "tty: PASS pseudo\n", 20)
        output = self.ready(before, "a shell on a pseudoterminal")
        for part in ("$ echo 하나 둘 | cat | wc\n1 2 11\n", "$ sleep 100 | cat\n^C\n",
                     "$ echo $?\n130\n", "$ exit 3\n!\ntty: PASS pseudo\n"):
            if part not in output:
                raise AssertionError(f"{part!r} is missing in {output!r}")

    def leave(self) -> None:
        before = self.begin("exit 9")
        self.wait_seen(before, "종료 코드: 9\n", 20)
        self._ready_input()

    def crashes(self) -> None:
        """A shell that dies comes back with the terminal; so does its child."""
        self.enter()
        self.expect("sh", "머꼬 UNIX 셸입니다. help로 도움말, exit로 나갑니다.\n")
        self.expect("exit 4", "")
        self.expect("echo $?", "4\n")
        before = self.press("ctrl-d")
        self.wait_seen(before, "종료 코드: 0\n", 20)
        self._ready_input()

    def windows(self) -> None:
        """Independent shells; closing one takes its jobs along."""
        self.setup_windows()
        for index in (2, 3):
            self.focus(index)
            self.enter()
            self.modes[index] = self.hangul
        self.focus(2)
        self.expect("echo two > two", "")
        self.focus(3)
        self.expect("cat two ; sleep 100 &", "two\n[1] 실행 중  sleep 100\n")
        self.begin("cat | cat")
        before = self.click_close(3)
        self.wait_seen(before, "콘솔을 닫습니다", 20)
        self.focus(2)
        self.expect("echo alive | cat", "alive\n")
        self.leave()


PARTS = {
    "commands": (ShellConsole.commands, ShellConsole.directories),
    "jobs": (ShellConsole.interrupts, ShellConsole.hasty, ShellConsole.recovery),
    "windows": (ShellConsole.pseudoterminal, ShellConsole.leave, ShellConsole.crashes,
                ShellConsole.windows),
}


def run(part: str, ahci: bool, log: str) -> None:
    with tempfile.TemporaryDirectory(prefix="shell-regression64-") as temporary:
        lines = "하나 둘셋넷\n".encode() * 4000
        image = build_image(Path(temporary), "unix_tty_probe64.c", {"home/hangul.txt": lines})
        with ShellConsole(str(image), ahci, log) as console:
            console._ready_input()
            console.enter()
            for step in PARTS[part]:
                step(console)
                print(f"{part}: {step.__name__}: PASS", flush=True)
        if part == "commands":
            found = layout.verify_ext2(image, "not clean", ("/home/n",))
            if found["/home/n"] != b"1\n2\n":
                raise AssertionError("file from the shell is missing on disk")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ahci", action="store_true")
    parser.add_argument("--part", choices=PARTS, help="only this part, else all in turn")
    parser.add_argument("--log", default="/tmp/mowkow-shell-64.log", help="serial log")
    args = parser.parse_args()
    for part in [args.part] if args.part else PARTS:
        run(part, args.ahci, args.log)


if __name__ == "__main__":
    main()
