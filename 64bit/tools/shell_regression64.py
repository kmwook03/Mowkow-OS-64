#!/usr/bin/env python3
"""The bundled init, shell and tools in a console window, typed at like a user."""
from __future__ import annotations

import argparse
import subprocess
import tempfile
import time
from pathlib import Path

import mkfat32_64 as layout
from ext2_regression64 import build_image, debugfs
from process_regression64 import ProcessConsole

ROOT = Path(__file__).resolve().parents[2]
# Two users with a group in common, and one whose name starts like another.
ACCOUNTS = {
    "etc/passwd": b"root:x:0:0:root:/home:/bin/sh\na:x:1001:1001::/home/a:/bin/sh\n"
                  b"ab:x:1003:1003::/:\nb:x:1002:1002::/home/b:",
    "etc/group": b"root:x:0:\na:x:1001:\nb:x:1002:\nteam:x:2000:b,a\nother:x:2001:ab\n",
    "home/a/seed": b"", "home/b/seed": b"",
}


class ShellConsole(ProcessConsole):
    cwd = "~"

    def enter(self) -> None:
        before = len(self.text())
        self.type("sh")
        self._send(["ret"])
        self.wait_seen(before, "~ $ ", 20)
        self.cwd = "~"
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

    def expect(self, command: str, wanted: str, cwd: str | None = None) -> None:
        """`cwd` is where the prompt is afterwards, if elsewhere."""
        before = self.begin(command)
        self.cwd = cwd or self.cwd
        output = self.ready(before, command)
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

    def korean(self) -> None:
        """Type the names through the IME, including direct exec and a child shell."""
        self.expect("새폴더 자료 ; 이동 자료 ; 위치", "/home/자료\n", "~/자료")
        self.expect("출력 내용 > 글 ; 출력 숨김 > .파일 ; 목록", "글\n")
        self.expect("/bin/목록 -a .", ".\n..\n글\n.파일\n")
        self.expect("ls 글 ; 목록 | 세기", "글\n1 1 4\n")
        self.expect("sh -c '읽기 글 | 세기 ; 종료 5' ; 출력 $?", "1 1 7\n5\n")
        self.expect("목록 없음 ; 출력 $?", "목록: 없음: 그런 파일이나 디렉터리가 없습니다\n1\n")
        self.expect("삭제 글 .파일 ; 이동 .. ; 폴더삭제 자료", "", "~")
        self.expect("대기 0 ; 작업 ; 출력 완료", "완료\n")
        self.expect("앞으로 ; 뒤로", "sh: 그런 작업이 없습니다.\n" * 2)
        self.expect("도움말 | 세기 > /dev/null ; 출력 $?", "0\n")

    def directories(self) -> None:
        self.expect("출력 ~ ~/글 a~ ~user", "/home /home/글 a~ ~user\n")
        self.expect(r"""echo '~' "~/글" \~ ''~""", "~ ~/글 ~ ~\n")
        self.expect("mkdir /home2 ; cd /home2", "", "/home2")
        self.expect("echo 한글 > ~/글 ; cat < ~/글 ; 읽기 ~/글", "한글\n한글\n")
        self.expect("이동 ~ ; 위치 ; 삭제 글 ; 폴더삭제 /home2", "/home\n", "~")
        self.expect("mkdir 새폴더 ; cd none", "cd: none: 그런 파일이나 디렉터리가 없습니다\n")
        self.cwd = "~/새폴더"
        self.expect("cd ~/새폴더", "")
        self.expect("echo 안녕 > 글.txt ; cat /home/새폴더/글.txt", "안녕\n")
        self.cwd = "~"
        self.expect("cd ..", "")
        self.expect("rm 새폴더/글.txt && rmdir 새폴더 ; cat 새폴더/글.txt 2>/dev/null ; echo $?", "1\n")
        self.cwd = "/tmp"
        self.expect("cd /tmp", "")
        self.expect("cat /home/n > copy && wc copy", "2 2 4\n")
        self.cwd = "~"
        self.expect("cd", "")

    def python(self) -> None:
        self.expect("python -c 'print(1+2)'", "3\n")
        self.expect("출력 한글 | 파이썬 시험.py 값 > 결과 ; 읽기 결과", "내용 한글 값\n")
        self.expect("echo 'print(42)' | python | wc", "1 1 3\n")
        self.expect("python -c 'import sys; sys.exit(17)' ; echo $?", "17\n")
        self.expect("python -c 'print(missing)' 2> 오류 ; echo $? ; cat 오류",
                    "1\n파이썬: NameError\n")
        self.expect("python -c 'import sys; print(42,file=sys.stderr)' 2> err ; cat err", "42\n")
        before = self.begin("python -c 'while True: pass'")
        self.ready(self.press("ctrl-c", 1), "Ctrl-C during a loop")
        self.expect("echo $?", "130\n")
        for command, expression in (("파이썬", "n=37"), ("python", "n=4")):
            before = self.begin(command)
            self.wait_seen(before, ">>> ", 20)
            if command == "python":
                self.wait_seen(self.begin("n"), "NameError\n>>> ", 10)
            self.wait_seen(self.begin(expression), ">>> ", 10)
            result = "38" if command == "파이썬" else "5"
            self.wait_seen(self.begin("n+1"), f"{result}\n>>> ", 10)
            self.wait_seen(self.begin("print('한글')"), "한글\n>>> ", 10)
            self.ready(self.press("ctrl-d"), "leaving Python")

    def python_windows(self) -> None:
        self.setup_windows()
        for index in (1, 2):
            self.focus(index)
            self.enter()
            self.wait_seen(self.begin("python"), ">>> ", 20)
            self.wait_seen(self.begin(f"n={index}"), ">>> ", 10)
            self.modes[index] = self.hangul
        for index in (1, 2):
            self.focus(index)
            self.wait_seen(self.begin("n+3"), f"{index + 3}\n>>> ", 10)
            self.ready(self.press("ctrl-d"), "closing a Python session")
            self.leave()

    def mowkow(self) -> None:
        self.expect("echo 6 | 머꼬 계산.mk > 답 ; echo $? ; cat 답", "0\n11\n")
        self.expect("mowkow 없는파일 2> 오류 ; echo $?", "1\n")
        self.wait_seen(self.begin("머꼬"), ">> ", 20)
        self.wait_seen(self.begin("(정의 값 37)"), ">> ", 10)
        self.wait_seen(self.begin("(+ 값 1)"), "38\n>> ", 10)
        self.ready(self.press("ctrl-d"), "leaving Mowkow")
        self.wait_seen(self.begin("mowkow"), ">> ", 20)
        self.wait_seen(self.begin("값"), "이름 '값'을(를) 찾을 수 없습니다.", 10)
        self.ready(self.press("ctrl-c"), "interrupting Mowkow")
        self.expect("echo $?", "130\n")

    def mowkow_windows(self) -> None:
        self.setup_windows()
        for index in (1, 2, 3):
            self.focus(index)
            self.enter()
            if index == 3:
                self.wait_seen(self.begin("python"), ">>> ", 20)
                self.wait_seen(self.begin("n=42"), ">>> ", 10)
            else:
                self.wait_seen(self.begin("머꼬"), ">> ", 20)
                self.wait_seen(self.begin(f"(정의 값 {index})"), ">> ", 10)
            self.modes[index] = self.hangul
        for index in (1, 2, 3):
            self.focus(index)
            if index == 3:
                self.wait_seen(self.begin("n"), "42\n>>> ", 10)
            else:
                self.wait_seen(self.begin("(+ 값 2)"), f"{index + 2}\n>> ", 10)
            self.ready(self.press("ctrl-d"), "closing an interpreter")
            self.leave()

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

    def answer(self, before: int, question: str, text: str) -> int:
        self.wait_seen(before, question, 20)
        before = len(self.text())
        self.type(text)
        self._send(["ret"])
        return before

    def set_password(self, name: str, password: str, again: str, result: str) -> None:
        before = self.answer(self.begin(f"passwd {name}"), "새 비밀번호: ", password)
        before = self.answer(before, "다시: ", again)
        output = self.ready(before, "passwd")
        # Nothing typed shows.
        if output != f"\n{result}\n":
            raise AssertionError(f"passwd {name}: {output!r}")

    def log_in(self, name: str, password: str, home: str) -> None:
        self.cwd = "~"
        before = self.answer(self.begin_login(), "사용자: ", name)
        before = self.answer(before, "비밀번호: ", password)
        output = self.ready(before, f"login of {name}")
        if output != "\n머꼬 UNIX 셸입니다. help로 도움말, exit로 나갑니다.\n":
            raise AssertionError(f"login of {name}: {output!r}")

        self.expect("출력 ~ ; 위치", f"{home}\n{home}\n")

    def begin_login(self) -> int:
        before = len(self.text())
        self.type("sh")
        self._send(["ret"])
        return before

    def users(self) -> None:
        """Passwords, and what root, a and b may do to each other's files."""
        denied, refused = "권한이 없습니다", "허용되지 않습니다"
        self.expect("id", "uid=0(root) gid=0(root) groups=0(root)\n")
        self.set_password("ab", "cherry", "cherry", "비밀번호를 바꿨습니다.")
        self.set_password("a", "apple", "apply", "passwd: 비밀번호가 서로 다릅니다")
        self.set_password("a", "apple", "apple", "비밀번호를 바꿨습니다.")
        self.set_password("b", "berry", "berry", "비밀번호를 바꿨습니다.")
        self.set_password("b", "banana", "banana", "비밀번호를 바꿨습니다.")
        self.expect("passwd c", "passwd: 그런 사용자가 없습니다\n")
        self.expect("echo root > rootfile", "")
        self.expect("사용자전환 b", "머꼬 UNIX 셸입니다. help로 도움말, exit로 나갑니다.\n", "~")
        self.expect("사용자정보", "uid=1002(b) gid=1002(b) groups=1002(b),2000(team)\n")
        self.expect("exit", "", "~")
        self.leave()

        # Not root, whose account is still locked, nor a with b's or the old password.
        before = self.begin_login()
        for name, password in (("root", "apple"), ("a", "banana"), ("b", "berry")):
            before = self.answer(before, "사용자: ", name)
            before = self.answer(before, "비밀번호: ", password)
            self.wait_seen(before, "로그인할 수 없습니다.\n", 20)
        self.wait_seen(before, "종료 코드: 1\n", 20)
        self._ready_input()

        self.log_in("a", "apple", "/home/a")
        self.expect("id", "uid=1001(a) gid=1001(a) groups=1001(a),2000(team)\n")
        self.expect("echo mine > note && echo mine > /tmp/note && cat note /home/rootfile",
                    "mine\nroot\n")
        self.expect("cat /etc/shadow", f"cat: /etc/shadow: {denied}\n")
        self.expect("echo x > /etc/passwd", f"sh: /etc/passwd: {denied}\n")
        self.expect("rm /home/rootfile", f"rm: /home/rootfile: {denied}\n")
        for command in ("su", "su b", "login", "passwd a", "로그인", "비밀번호 a"):
            self.expect(command, f"{command.split()[0]}: root만 할 수 있습니다. "
                        "exit로 나가 다시 로그인하십시오\n")
        self.leave()

        self.log_in("b", "banana", "/home/b")
        self.expect("cat /home/a/note", "mine\n")
        self.expect("echo x >> /home/a/note", f"sh: /home/a/note: {denied}\n")
        self.expect("rm /home/a/note", f"rm: /home/a/note: {denied}\n")
        self.expect("rm /tmp/note", f"rm: /tmp/note: {refused}\n")
        self.expect("cat /home/user/x", f"cat: /home/user/x: {denied}\n")
        self.leave()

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
    "mowkow": (ShellConsole.mowkow, ShellConsole.leave, ShellConsole.mowkow_windows),
    "python": (ShellConsole.python, ShellConsole.leave, ShellConsole.python_windows),
    "commands": (ShellConsole.commands, ShellConsole.korean, ShellConsole.directories),
    "jobs": (ShellConsole.interrupts, ShellConsole.hasty, ShellConsole.recovery),
    "windows": (ShellConsole.pseudoterminal, ShellConsole.leave, ShellConsole.crashes,
                ShellConsole.windows),
    "users": (ShellConsole.users,),
}


def check_accounts(image: Path) -> None:
    """The passwords on disk, as the host's crypt sees them, for root's eyes only."""
    lines = debugfs(image, "cat /etc/shadow").splitlines()
    hashes = {line.split(":")[0]: line.split(":")[1] for line in lines}
    if list(hashes) != ["root", "user", "ab", "a", "b"] or hashes["root"] != "*":
        raise AssertionError(f"accounts on disk: {lines}")
    for name, password in (("a", "apple"), ("b", "banana"), ("ab", "cherry")):
        salt = hashes[name].split("$")[2]
        made = subprocess.run(["openssl", "passwd", "-5", "-salt", salt, password],
                              capture_output=True, text=True, check=True, timeout=30).stdout
        if made.strip() != hashes[name]:
            raise AssertionError(f"hash of {name}: {hashes[name]}")
    if hashes["a"].split("$")[2] == hashes["b"].split("$")[2]:
        raise AssertionError("two passwords share a salt")
    text = debugfs(image, "stat /etc/shadow")
    if "Mode:  0600" not in text or "User:     0   Group:     0 " not in text:
        raise AssertionError(text)
    if "shadow." in debugfs(image, "ls /etc"):
        raise AssertionError("a draft of the shadow file is left")


def run(part: str, ahci: bool, log: str) -> None:
    with tempfile.TemporaryDirectory(prefix="shell-regression64-") as temporary:
        lines = "하나 둘셋넷\n".encode() * 4000
        files = {"home/hangul.txt": lines, **(ACCOUNTS if part == "users" else {})}
        if part == "mowkow":
            files["home/계산.mk"] = "(쓰기 (+ (읽기) 5))\n".encode()
        if part == "python":
            files["home/시험.py"] = (
                "import sys, gc, helper, time\n"
                "start = time.ticks_ms()\n"
                "time.sleep_ms(20)\n"
                "assert time.ticks_ms() >= start + 20\n"
                "assert time.time() > 0\n"
                "with open('바이트', 'wb') as b:\n"
                "    b.write(b'abc')\n"
                "with open('바이트', 'rb') as b:\n"
                "    b.seek(1)\n"
                "    assert b.tell() == 1 and b.read() == b'bc'\n"
                "with open('글', 'w') as f:\n"
                "    f.write(helper.message + ' ' + input())\n"
                "for i in range(60):\n"
                "    f = open('글')\n"
                "    gc.collect()\n"
                "print(f.read(), sys.argv[1])\n"
            ).encode()
            files["home/helper.py"] = "message = '내용'\n".encode()
        image = build_image(Path(temporary), "unix_tty_probe64.c", files)
        with ShellConsole(str(image), ahci, log) as console:
            console._ready_input()
            console.enter()
            for step in PARTS[part]:
                step(console)
                print(f"{part}: {step.__name__}: PASS", flush=True)
        if part == "users":
            check_accounts(image)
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
