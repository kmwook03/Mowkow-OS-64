"""Check image selection and verified downloads without network access."""
from __future__ import annotations

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "64bit/tools"))
import unix_deps64 as deps  # noqa: E402


class UnixImage64Test(unittest.TestCase):
    def plan(self, *goals: str) -> str:
        env = {key: value for key, value in os.environ.items()
               if not key.startswith("UNIX64_") and key not in ("MAKEFLAGS", "MFLAGS")}
        with tempfile.TemporaryDirectory() as folder:
            result = subprocess.run(
                ["make", "-n", *goals, f"BUILD64_DIR={folder}/build", f"IMG64_DIR={folder}/img"],
                cwd=ROOT, env=env, text=True, capture_output=True, timeout=30, check=True)
        self.assertNotIn("overriding recipe", result.stderr)
        return result.stdout

    def test_default_images(self) -> None:
        for goal, arch, other, image in (
                ("run64", "x86_64", "aarch64", "mowkow64-nano-busybox.img"),
                ("aarch64", "aarch64", "x86_64", "root-nano-busybox.ext2")):
            with self.subTest(goal=goal):
                plan = self.plan(goal)
                self.assertIn(image, plan)
                self.assertIn(f"out/unix64/{arch}/sysroot/usr/lib", plan)
                self.assertNotIn(f"out/unix64/{other}/sysroot", plan)
                for name in ("nano", "나노", "ash", "sh", "복사"):
                    self.assertIn(f"rootfs-nano-busybox/bin/{name}\n", plan)
                self.assertNotIn("/bin/sh.elf ", plan)

    def test_pi_sd_uses_the_boot_manifest_and_matching_unix_root(self) -> None:
        for flags, suffix in (([], "-nano-busybox"), (["UNIX64_NANO=0", "UNIX64_BUSYBOX=0"], "")):
            plan = self.plan("aarch64-stage", "aarch64-sd", *flags)
            stage, = (line for line in plan.splitlines() if "stage_aarch64_boot.py " in line)
            disk, = (line for line in plan.splitlines() if " --aarch64 " in line)
            self.assertIn(f"/img/pi5{suffix}.img ", disk)
            self.assertIn(f"/aarch64/root{suffix}.ext2 ", disk)
            self.assertEqual(stage.split("config.txt=", 1)[1], disk.split("config.txt=", 1)[1])
            self.assertIn("/aarch64/kernel_2712.img ", disk)
            self.assertNotIn("aarch64-qemu", disk)

    def test_virt_regression_orders_private_stages_for_each_shell(self) -> None:
        stages = ["boot", "storage", "login", "input", "process", "shutdown"]
        for flags, suffix in (([], "-nano-busybox"), (["UNIX64_NANO=0", "UNIX64_BUSYBOX=0"], "")):
            plan = self.plan("test-a64-qemu", "BOOT_TEST64=1", "A64_QEMU_WORK_DISK=keep", *flags)
            commands = plan.split("run_stage ")[1:]
            self.assertEqual([command.split()[0] for command in commands], stages)
            for stage, command in zip(stages, commands):
                self.assertIn(f"/aarch64_{stage}64.py ", command)
                self.assertNotIn("keep", command)
                self.assertEqual("--destructive" in command, stage == "storage")
                self.assertEqual("--no-nano" in command, stage == "input" and not suffix)
                self.assertEqual(f"/aarch64-qemu{suffix}.img" in command, stage != "boot")
        boot = self.plan("test-a64-qemu-boot")
        self.assertNotIn("--disk", boot)
        self.assertNotIn("unix_deps64.py", boot)

    def test_virt_work_disk_and_destructive_boot(self) -> None:
        for flags, suffix in (([], "-nano-busybox"), (["UNIX64_NANO=0", "UNIX64_BUSYBOX=0"], "")):
            plan = self.plan("run-a64-qemu", *flags)
            self.assertIn(f'--work-disk "out/aarch64-qemu/work{suffix}.img"', plan)
        plan = self.plan("run-a64-qemu", "BOOT_TEST64=1", "A64_QEMU_WORK_DISK=keep.img")
        self.assertIn("--disposable", plan)
        self.assertNotIn("keep.img", plan)

    def test_minimal_and_regression_disks(self) -> None:
        for goals in (("run64", "UNIX64_NANO=0", "UNIX64_BUSYBOX=0"), ("test64-shell",)):
            with self.subTest(goals=goals):
                plan = self.plan(*goals)
                self.assertIn("/bin/sh.elf ", plan)
                self.assertIn("/rootfs/bin/sh\n", plan)
                self.assertNotIn("unix_deps64.py", plan)
                self.assertNotIn("busybox.elf", plan)
                self.assertNotIn("/bin/nano.elf", plan)

    def test_download_published_only_after_verification(self) -> None:
        expected = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"

        def download(command: list[str], **kwargs: object) -> None:
            Path(command[command.index("-o") + 1]).write_bytes(b"abc")

        with tempfile.TemporaryDirectory() as folder:
            target = Path(folder) / "archive"
            with patch.object(deps.subprocess, "run", side_effect=download) as curl:
                with self.assertRaises(ValueError):
                    deps.fetch(target, "https://example.invalid/archive", "0" * 64)
                self.assertEqual(list(target.parent.iterdir()), [])
                deps.fetch(target, "https://example.invalid/archive", expected)
                deps.fetch(target, "https://example.invalid/archive", expected)
                self.assertEqual(curl.call_count, 2)
                self.assertEqual(target.read_bytes(), b"abc")
