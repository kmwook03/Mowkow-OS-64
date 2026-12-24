#!/usr/bin/env python3
"""Sockets on a disposable image.

tests/unix_socket_probe64.c checks itself; this boots it, types its modes and
closes the window of one that waits forever.
"""
from __future__ import annotations

import argparse
import tempfile
from pathlib import Path

from ext2_regression64 import build_image
from process_regression64 import ProcessConsole

LOCAL_MODES = {
    "streams": "flags, limits, half close and both directions at once",
    "names": "socket files, refusals, a full queue and permissions",
    "interrupts": "EINTR and restart of accept and receive",
    "exhaust": "tables that run out and recover",
    "races": "close and shutdown under threads that wait",
}


class SocketConsole(ProcessConsole):
    def probe(self, mode: str) -> None:
        output = self.run(f"iolaunch {mode}")
        if f"socket: PASS {mode}\n" not in output or "종료 코드: 0\n" not in output:
            raise AssertionError(f"probe {mode}: {output!r}; see {self.log_path}")

    def close_waiting(self) -> None:
        self.setup_windows()
        for _ in range(2):
            before = self.start_app(3, "iolaunch block", "socket: WAIT\nsocket: WAIT\n")
            self.click_close(3)
            self.wait_seen(before, "종료 코드: 129\n", 20)
            self.reopen_last()
        self.focus(0)
        self.probe("streams")


def run(ahci: bool, log: str) -> None:
    with tempfile.TemporaryDirectory(prefix="socket-regression64-") as temporary:
        image = build_image(Path(temporary), "unix_socket_probe64.c")
        with SocketConsole(str(image), ahci, log) as console:
            for mode, what in LOCAL_MODES.items():
                console.probe(mode)
                print(f"{what}: PASS", flush=True)
            console.close_waiting()
            print("window close during accept and receive: PASS", flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ahci", action="store_true")
    parser.add_argument("--log", default="/tmp/mowkow-socket-64.log", help="serial log")
    args = parser.parse_args()
    run(args.ahci, args.log)


if __name__ == "__main__":
    main()
