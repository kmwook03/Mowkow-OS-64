"""Exercise the UNIX nano adapter against a real PTY with a separate control pipe."""

from __future__ import annotations

import os
from pathlib import Path
import pty
import signal
import subprocess
import tempfile
import termios
import unittest


ROOT = Path(__file__).resolve().parents[2]
PORT = ROOT / "64bit/nano64/unix"


class NanoTerminalTest(unittest.TestCase):
    def test_raw_resize_and_restore(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nano-tty-") as folder:
            executable = Path(folder) / "adapter"
            subprocess.run([os.environ.get("HOST_CC", "cc"), "-std=c11", "-D_GNU_SOURCE",
                            "-Wall", "-Wextra", "-Werror", "-I", PORT,
                            PORT / "terminal64.c", ROOT / "64bit/tests/nano_terminal64_host.c",
                            "-o", executable], check=True, timeout=30)
            master, slave = pty.openpty()
            try:
                termios.tcsetwinsize(slave, (24, 80))
                original = termios.tcgetattr(slave)
                with subprocess.Popen([executable], stdin=slave, stdout=slave,
                                      stderr=subprocess.PIPE) as child:
                    try:
                        self.assertIsNotNone(child.stderr)
                        self.assertEqual(child.stderr.readline(), b"raw\n")
                        self.assertFalse(termios.tcgetattr(slave)[3] &
                                         (termios.ICANON | termios.ECHO | termios.ISIG))
                        child.send_signal(signal.SIGWINCH)
                        self.assertEqual(child.stderr.readline(), b"resize\n")
                        os.write(master, "글\x1b[A\x13\r".encode())
                        self.assertEqual(child.wait(timeout=5), 0)
                    finally:
                        if child.poll() is None:
                            child.kill()
                self.assertEqual(termios.tcgetattr(slave), original)
                expected = ("\x1b[?25l\x1b[2;4H\x1b[0;7m한글"
                            "\x1b[0m\x1b[?25h\x1b[2J\x1b[H").encode()
                output = bytearray()
                os.set_blocking(master, False)
                while len(output) < len(expected):
                    output.extend(os.read(master, 256))
                self.assertEqual(output, expected)
            finally:
                os.close(slave)
                os.close(master)
