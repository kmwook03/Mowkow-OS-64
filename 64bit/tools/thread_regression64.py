#!/usr/bin/env python3
"""Threads on a disposable image.

tests/unix_thread_probe64.c checks itself; this boots it, types its modes and
closes the window of a process whose threads all wait.
"""
from __future__ import annotations

import argparse
import tempfile
from pathlib import Path

from ext2_regression64 import build_image
from process_regression64 import ProcessConsole


class ThreadConsole(ProcessConsole):
    def probe(self, mode: str) -> None:
        output = self.run(f"iolaunch {mode}")
        if f"thread: PASS {mode}\n" not in output or "종료 코드: 0\n" not in output:
            raise AssertionError(f"probe {mode}: {output!r}; see {self.log_path}")

    def close_waiting(self) -> None:
        self.setup_windows()
        for _ in range(2):
            before = self.start_app(3, "iolaunch block", "thread: WAIT\n")
            self.click_close(3)
            self.wait_seen(before, "종료 코드: 129\n", 20)
            self.reopen_last()
        self.focus(0)
        self.probe("run")


def run(ahci: bool, log: str) -> None:
    with tempfile.TemporaryDirectory(prefix="thread-regression64-") as temporary:
        image = build_image(Path(temporary), "unix_thread_probe64.c")
        with ThreadConsole(str(image), ahci, log) as console:
            console.probe("run")
            print("preemption, TLS, FP, mutual exclusion, wakes, reuse: PASS", flush=True)
            console.probe("files")
            print("shared descriptors, directory, arena, wait and fork: PASS", flush=True)
            console.probe("signals")
            print("thread and process signals, stop and continue: PASS", flush=True)
            console.probe("ends")
            print("exit, fault, kill and exec with waiting threads: PASS", flush=True)
            console.probe("maps")
            print("mappings changed under I/O, fork and other threads: PASS", flush=True)
            console.close_waiting()
            print("window close with waiting threads: PASS", flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ahci", action="store_true")
    parser.add_argument("--log", default="/tmp/mowkow-thread-64.log", help="serial log")
    args = parser.parse_args()
    run(args.ahci, args.log)


if __name__ == "__main__":
    main()
