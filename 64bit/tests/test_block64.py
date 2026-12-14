from __future__ import annotations

import os
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


class Block64Test(unittest.TestCase):
    def test_native_request_boundaries(self) -> None:
        self.run_fixture([])

    def test_superfloppy_has_no_slices(self) -> None:
        self.run_fixture(["-DSUPERFLOPPY64"])

    def run_fixture(self, defines: list[str]) -> None:
        compiler = os.environ.get("HOST_CC", "cc")
        with tempfile.TemporaryDirectory(prefix="block64-") as temporary:
            executable = Path(temporary) / "block64_host"
            subprocess.run(
                [
                    compiler,
                    "-std=c11",
                    "-Wall",
                    "-Wextra",
                    "-Werror",
                    *defines,
                    f"-I{ROOT / '64bit' / 'src64' / 'include'}",
                    str(ROOT / "64bit" / "tests" / "block64_host.c"),
                    str(ROOT / "64bit" / "src64" / "drivers" / "block64.c"),
                    "-o",
                    str(executable),
                ],
                check=True,
                cwd=ROOT,
            )
            subprocess.run([str(executable)], check=True, cwd=ROOT)


if __name__ == "__main__":
    unittest.main()
