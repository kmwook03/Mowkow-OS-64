from __future__ import annotations

import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


class KernelLayout64Test(unittest.TestCase):
    def test_kernel_static_storage_cannot_overlap_the_app_window(self) -> None:
        with tempfile.TemporaryDirectory(prefix="kernel-layout64-") as temporary:
            folder = Path(temporary)
            for size, valid in ((0x200000, True), (0x300000, False)):
                source, obj, executable = (folder / name for name in
                                           ("layout.S", "layout.o", "layout.elf"))
                source.write_text(".text\n.global _start\n_start: ret\n"
                                  f".bss\n.skip {size}\n")
                subprocess.run(["x86_64-elf-gcc", "-c", str(source), "-o", str(obj)],
                               check=True, cwd=ROOT, capture_output=True)
                result = subprocess.run(
                    ["x86_64-elf-ld", "--defsym=KERNEL_MAX_BYTES=524288", "-T",
                     str(ROOT / "64bit/src64/kernel/kernel64.ld"), str(obj),
                     "-o", str(executable)], cwd=ROOT, capture_output=True, text=True)
                self.assertEqual(result.returncode == 0, valid, result.stderr)
                if not valid:
                    self.assertIn("overlaps the fixed application image window", result.stderr)
