from __future__ import annotations

import os
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


class Tty64Test(unittest.TestCase):
    def test_line_discipline_jobs_keys_and_preedit(self) -> None:
        source = ROOT / "64bit" / "src64"
        with tempfile.TemporaryDirectory(prefix="tty64-") as temporary:
            executable = Path(temporary) / "tty64"
            subprocess.run(
                [os.environ.get("HOST_CC", "cc"), "-O2", "-std=c11", "-Wall", "-Wextra",
                 "-Werror", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                 "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                 "-idirafter", str(source / "include"),
                 str(ROOT / "64bit" / "tests" / "tty64_host.c"),
                 str(source / "kernel" / "console_queue64.c"),
                 str(source / "drivers" / "keyboard64.c"),
                 *(str(source / "lib" / name) for name in
                   ("fifo64.c", "hangul64.c", "utf864.c", "keymap64.c")),
                 "-o", str(executable)],
                check=True, cwd=ROOT,
            )
            subprocess.run([str(executable)], check=True, cwd=ROOT, timeout=30)


if __name__ == "__main__":
    unittest.main()
