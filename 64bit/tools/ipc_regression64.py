#!/usr/bin/env python3
"""Pipes, signals and process groups on a disposable image.

tests/unix_ipc_probe64.c checks itself; this boots it, types its modes and
closes the window of one that waits forever.
"""
from __future__ import annotations

import argparse
import tempfile
from pathlib import Path

from ext2_regression64 import build_image
from process_regression64 import ProcessConsole


class IpcConsole(ProcessConsole):
    def probe(self, mode: str) -> None:
        output = self.run(f"iolaunch {mode}")
        if f"ipc: PASS {mode}\n" not in output or "종료 코드: 0\n" not in output:
            raise AssertionError(f"probe {mode}: {output!r}; see {self.log_path}")

    def close_waiting(self) -> None:
        """A window closed on a pipe wait takes parent and child with it."""
        self.setup_windows()
        for _ in range(2):
            before = self.start_app(3, "iolaunch block", "ipc: WAIT\nipc: WAIT\n")
            self.click_close(3)
            self.wait_seen(before, "종료 코드: 143\n", 20)
            self.reopen_last()
        self.focus(0)
        self.probe("pipes")


def run(ahci: bool, log: str) -> None:
    with tempfile.TemporaryDirectory(prefix="ipc-regression64-") as temporary:
        image = build_image(Path(temporary), "unix_ipc_probe64.c")
        with IpcConsole(str(image), ahci, log) as console:
            console.probe("pipes")
            print("EOF, EPIPE, backpressure and exec'd pipelines: PASS", flush=True)
            console.probe("signals")
            print("handlers, EINTR and restart, stop and continue, groups: PASS", flush=True)
            console.close_waiting()
            print("window close during a pipe wait: PASS", flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ahci", action="store_true")
    parser.add_argument("--log", default="/tmp/mowkow-ipc-64.log", help="serial log")
    args = parser.parse_args()
    run(args.ahci, args.log)


if __name__ == "__main__":
    main()
