#!/usr/bin/env python3
"""The terminal of a UNIX program on a disposable image, typed at like a user.

tests/unix_tty_probe64.c reports the bytes it reads and checks the rest.
"""
from __future__ import annotations

import argparse
import tempfile
import time
from pathlib import Path

from ext2_regression64 import build_image
from process_regression64 import ProcessConsole


def got(text: str) -> str:
    return "tty: GOT" + "".join(f" {byte:02x}" for byte in text.encode()) + "\n"


class TtyConsole(ProcessConsole):
    def start(self, mode: str, ready: str) -> int:
        self._ready_input()
        before = len(self.text())
        self.type(f"iolaunch {mode}")
        self._send(["ret"])
        self.wait_seen(before, ready, 20)
        self.hangul = False
        time.sleep(0.2)
        return before

    def passed(self, before: int, mode: str) -> str:
        self.wait_seen(before, f"tty: PASS {mode}\n종료 코드: 0\n", 20)
        output = self.text()[before:]
        if "FAIL" in output or "EXCEPTION" in output:
            raise AssertionError(f"{mode}: {output!r}; see {self.log_path}")
        return output

    def press(self, keys: list[str]) -> None:
        for key in keys:
            self._send(key.split("-"))

    def expect(self, text: str, keys: list[str]) -> None:
        before = len(self.text())
        self.press(keys)
        self.wait_seen(before, got(text), 10)

    def language(self) -> None:
        self.press(["shift-spc"])

    def lines(self) -> None:
        """A child reads the keyboard: editing, end of file, Hangul."""
        before = self.start("line", "tty: LINE\n")
        self.expect("ac\n", ["a", "b", "backspace", "c", "ret"])
        self.expect("x", ["x", "ctrl-d", "ctrl-d"])
        self.wait_seen(before, got("x") + got(""), 10)
        self.passed(before, "line")
        before = self.start("line", "tty: LINE\n")
        self.language()
        # The syllable is typed, half undone, retyped, and shown once.
        self.expect("한글\n", ["g", "k", "s", "backspace", "s", "r", "m", "f", "ret"])
        self.language()
        self.expect("a\n", ["a", "ret"])
        self.expect("b\n", ["b", "ret"])
        if self.passed(before, "line").count("한글\n") != 1:
            raise AssertionError("echo of composed text")

    def raw(self) -> None:
        before = self.start("raw", "tty: RAW\n")
        self.expect("\x03", ["ctrl-c"])
        self.expect("\n", ["ret"])
        self.expect("\x7f", ["backspace"])
        self.expect("\x1b[A", ["up"])
        self.expect("\x1b[3~", ["delete"])
        self.expect("\x1bx", ["alt-x"])
        self.language()
        self.press(["g", "k"])
        time.sleep(0.3)
        if not self.text().endswith(got("\x1bx")):
            raise AssertionError("preedit reached the program")
        self.expect("하\x1b[D", ["left"])
        self.language()
        self.expect("q", ["q"])
        self.passed(before, "raw")

    def jobs(self) -> None:
        before = self.start("jobs", "tty: JOB\n")
        self.press(["a", "ctrl-z"])
        self.wait_seen(before, "^Ztty: STOPPED\n", 10)
        self.press(["ctrl-c"])
        self.passed(before, "jobs")

    def red(self) -> int:
        """Pixels of pure red on the display."""
        with tempfile.NamedTemporaryFile(suffix=".ppm") as picture:
            self._qmp({"execute": "screendump", "arguments": {"filename": picture.name}})
            pixels = Path(picture.name).read_bytes().split(b"\n", 3)[3]
        return sum(pixels[i:i + 3] == b"\xff\0\0" for i in range(0, len(pixels), 3))

    def screen(self) -> None:
        self.red()
        before = self.start("escape", "tty: SCREEN\n")
        if self.red() != 20 * 8 * 16:
            raise AssertionError(f"{self.red()} red pixels")
        self.press(["x"])
        if "\033" in self.passed(before, "screen"):
            raise AssertionError("escape sequence on the serial copy")
        # The prompt comes back in its own colors.
        self._ready_input()

    def size(self) -> None:
        before = self.start("size", "tty: SIZE\n")
        self.press(["f12"])
        self.passed(before, "size")
        self._ready_input()

    def interrupt_line(self) -> None:
        """Without a handler Ctrl-C ends the program and the prompt is usable."""
        before = self.start("wait", "tty: WAIT\n")
        self.press(["a", "ctrl-c"])
        self.wait_seen(before, "a^C종료 코드: 130\n", 10)
        self.run("help")

    def hangups(self) -> None:
        for mode, status in (("hangup", 6), ("wait", 129), ("ignore", 143)):
            before = self.start_app(3, f"iolaunch {mode}", "tty: WAIT\n")
            self.click_close(3)
            self.wait_seen(before, f"종료 코드: {status}\n", 20)
            self.reopen_last()
        self.focus(3)
        output = self.run("iolaunch check")
        if "tty: PASS check\n" not in output:
            raise AssertionError("the hangup handler's file is missing")


def run(ahci: bool, log: str) -> None:
    with tempfile.TemporaryDirectory(prefix="tty-regression64-") as temporary:
        image = build_image(Path(temporary), "unix_tty_probe64.c")
        with TtyConsole(str(image), ahci, log) as console:
            console.lines()
            print("child on the keyboard, line editing, EOF and Hangul: PASS", flush=True)
            console.raw()
            print("raw keys and hidden preedit: PASS", flush=True)
            console.jobs()
            console.interrupt_line()
            print("SIGTTIN, Ctrl-Z, Ctrl-C and foreground groups: PASS", flush=True)
            console.screen()
            print("cursor report, colors and erasing: PASS", flush=True)
            console.size()
            print("F12, window size and SIGWINCH: PASS", flush=True)
            console.press(["f12"])
            console._ready_input()
            console.setup_windows()
            console.hangups()
            print("window close: hangup, grace and forced end: PASS", flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ahci", action="store_true")
    parser.add_argument("--log", default="/tmp/mowkow-tty-64.log", help="serial log")
    args = parser.parse_args()
    run(args.ahci, args.log)


if __name__ == "__main__":
    main()
