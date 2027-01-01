"""Exercise both real kernel links without staging a disk or booting a board."""
from __future__ import annotations

import os
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


class Aarch64BuildTest(unittest.TestCase):
    def build(self, *goals: str) -> None:
        # Python closes the parent Make jobserver descriptors.
        env = os.environ.copy()
        env.pop("MAKEFLAGS", None)
        env.pop("MFLAGS", None)
        subprocess.run(
            ["make", "-s", "-j4", f"BUILD64_DIR={self.output}", *goals],
            cwd=ROOT, check=True, timeout=180, env=env,
        )

    def check_kernel(self, image: Path, physical: int) -> set[str]:
        directory = image.parent
        elf = (directory / "kernel64.elf").read_bytes()
        self.assertEqual(elf[:6], b"\x7fELF\x02\x01")
        self.assertEqual(struct.unpack_from("<H", elf, 18)[0], 183)
        entry, headers = struct.unpack_from("<QQ", elf, 24)
        kind, flags, offset, va, pa, size = struct.unpack_from("<IIQQQQ", elf, headers)
        self.assertEqual((kind, flags, pa), (1, 5, physical))
        self.assertEqual(entry, 0xffffff8000000000 + physical)
        self.assertEqual(va, entry)
        self.assertGreater(size, 0)
        self.assertEqual(image.read_bytes()[:size], elf[offset:offset + size])

        lines = (directory / "kernel64.map").read_text().splitlines()
        objects = {Path(line[5:]).relative_to(directory).as_posix()
                   for line in lines if line.startswith("LOAD ") and line.endswith(".o")}
        self.assertTrue({"vectors64.o", "user64.o", "boot_runtime64.o",
                         "kernel/process64.o", "lwip/core/init.o"} <= objects)
        return objects

    def test_isolated_kernel_images_and_incremental_rebuild(self) -> None:
        for tool in ("gcc", "ld", "objcopy"):
            if not shutil.which(os.getenv(f"A64_{tool.upper()}", f"aarch64-none-elf-{tool}")):
                self.skipTest(f"missing AArch64 {tool}")
        with tempfile.TemporaryDirectory(prefix="a64-boards-") as temporary:
            self.output = Path(temporary)
            pi = self.output / "aarch64/kernel_2712.img"
            virt = self.output / "aarch64-qemu/Image"
            self.build(str(pi), str(virt))
            pi_only = {"board64.o", "mailbox64.o", "gioaon64.o", "pcie64.o", "rp164.o",
                       "xhci64.o", "usb_xhci64.o", "usb_smoke64.o", "sdhci64.o", "pi5_power64.o"}
            pi_objects = self.check_kernel(pi, 0x80000)
            virt_objects = self.check_kernel(virt, 0x40080000)
            self.assertTrue(pi_only <= pi_objects)
            self.assertFalse(pi_only & virt_objects)
            self.assertIn("virt/board64.o", virt_objects)
            self.assertNotIn("virt/board64.o", pi_objects)
            self.assertFalse((self.output / "aarch64-boot").exists())

            # Rebuild one missing map and ensure the other board stays untouched.
            before = pi.stat().st_mtime_ns
            (virt.parent / "kernel64.map").unlink()
            self.build(str(virt), str(pi))
            self.check_kernel(virt, 0x40080000)
            self.assertEqual(pi.stat().st_mtime_ns, before)

            for enabled in (1, 0):
                self.build(f"BOOT_TEST64={enabled}", str(pi), str(virt))
                for image in (pi, virt):
                    probe = image.parent / "boot_smoke64.o"
                    self.assertEqual(b"aarch64_boot_smoke_storage64" in probe.read_bytes(),
                                     bool(enabled))
