"""Bounds of the kernel's word-wise memcpy and memset."""
from __future__ import annotations

import os
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


class Kstring64Test(unittest.TestCase):
    def test_offsets_and_lengths(self) -> None:
        with tempfile.TemporaryDirectory(prefix="kstring64-") as temporary:
            executable = Path(temporary) / "kstring64_host"
            subprocess.run(
                [os.environ.get("HOST_CC", "cc"), "-std=gnu11", "-O1", "-Wall", "-Wextra",
                 "-Werror", "-fno-builtin", "-fsanitize=address,undefined",
                 "-fno-sanitize-recover=all", f"-I{ROOT / '64bit/src64/include'}",
                 str(ROOT / "64bit/tests/kstring64_host.c"), "-o", str(executable)],
                check=True, timeout=60)
            subprocess.run([str(executable)], check=True, timeout=30)


if __name__ == "__main__":
    unittest.main()
