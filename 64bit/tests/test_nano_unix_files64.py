from __future__ import annotations

import os
from pathlib import Path
import subprocess
import tempfile
import unittest


ROOT = Path(__file__).resolve().parents[2]
PORT = ROOT / "64bit/nano64/unix"


class NanoFilesTest(unittest.TestCase):
    def test_snapshot_and_write_failures(self) -> None:
        with tempfile.TemporaryDirectory(prefix="nano-files-") as folder:
            executable = Path(folder) / "files"
            subprocess.run([os.environ.get("HOST_CC", "cc"), "-std=c11", "-D_GNU_SOURCE",
                            "-Wall", "-Wextra", "-Werror", "-fsanitize=undefined",
                            "-fno-sanitize-recover=all", "-I", PORT, PORT / "files64.c",
                            ROOT / "64bit/tests/nano_unix_files64_host.c",
                            *(f"-Wl,--wrap={name}" for name in ("read", "write", "fsync", "close")),
                            "-o", executable], check=True, timeout=30)
            subprocess.run([executable], cwd=folder, check=True, timeout=10)
