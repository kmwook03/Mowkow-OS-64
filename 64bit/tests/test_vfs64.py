from __future__ import annotations

import os
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "64bit" / "src64"


class Vfs64Test(unittest.TestCase):
    def test_components_and_limits(self) -> None:
        compiler = os.environ.get("HOST_CC", "cc")
        with tempfile.TemporaryDirectory(prefix="vfs-path64-") as temporary:
            executable = Path(temporary) / "vfs_path64_host"
            subprocess.run(
                [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                 "-fsanitize=undefined", "-fno-sanitize-recover=all",
                 "-idirafter", str(SOURCE / "include"),
                 str(ROOT / "64bit" / "tests" / "vfs_path64_host.c"),
                 str(SOURCE / "kernel" / "vfs_path64.c"),
                 str(SOURCE / "lib" / "utf864.c"),
                 "-o", str(executable)],
                check=True, cwd=ROOT,
            )
            subprocess.run([str(executable)], check=True, cwd=ROOT)

    def test_walk_mounts_and_references(self) -> None:
        compiler = os.environ.get("HOST_CC", "cc")
        with tempfile.TemporaryDirectory(prefix="vfs64-") as temporary:
            executable = Path(temporary) / "vfs64_host"
            subprocess.run(
                [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                 "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                 "-idirafter", str(SOURCE / "include"),
                 str(ROOT / "64bit" / "tests" / "vfs64_host.c"),
                 str(SOURCE / "kernel" / "vfs64.c"),
                 str(SOURCE / "kernel" / "vfs_path64.c"),
                 str(SOURCE / "lib" / "utf864.c"),
                 "-o", str(executable)],
                check=True, cwd=ROOT,
            )
            subprocess.run([str(executable)], check=True, cwd=ROOT)

    def test_tmpfs_files_and_mount(self) -> None:
        compiler = os.environ.get("HOST_CC", "cc")
        with tempfile.TemporaryDirectory(prefix="tmpfs64-") as temporary:
            executable = Path(temporary) / "tmpfs64_host"
            subprocess.run(
                [compiler, "-std=c11", "-Wall", "-Wextra", "-Werror",
                 "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
                 "-idirafter", str(SOURCE / "include"),
                 str(ROOT / "64bit" / "tests" / "tmpfs64_host.c"),
                 str(SOURCE / "kernel" / "tmpfs64.c"),
                 str(SOURCE / "kernel" / "vfs64.c"),
                 str(SOURCE / "kernel" / "vfs_path64.c"),
                 str(SOURCE / "lib" / "utf864.c"),
                 "-o", str(executable)],
                check=True, cwd=ROOT,
            )
            subprocess.run([str(executable)], check=True, cwd=ROOT)


if __name__ == "__main__":
    unittest.main()
