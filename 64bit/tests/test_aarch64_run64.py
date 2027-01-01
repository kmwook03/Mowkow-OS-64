"""Check work disk publication and the guest-only shutdown verdict."""
from __future__ import annotations

import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "64bit/tools"))
from aarch64_boot64 import guest_poweroff
from aarch64_run64 import prepare_disk
from aarch64_process64 import check_child
sys.path.pop(0)


class DesktopTest(unittest.TestCase):
    def test_first_copy_and_rebuilt_seed(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary) / "seed.img"
            disk = Path(temporary) / "work" / "guest.img"
            source.write_bytes(bytes(512) + b"seed")
            prepare_disk(source, disk)
            self.assertEqual(disk.read_bytes(), source.read_bytes())
            disk.write_bytes(bytes(512) + b"user")
            self.assertEqual(source.read_bytes(), bytes(512) + b"seed")
            source.write_bytes(bytes(512) + b"next")
            prepare_disk(source, disk)
            self.assertEqual(disk.read_bytes(), bytes(512) + b"user")
            for bad in (source, source.with_name("alias.img")):
                if bad != source:
                    bad.hardlink_to(source)
                with self.assertRaises(ValueError):
                    prepare_disk(source, bad)
            for data in (b"short", b"x" * 516):
                disk.write_bytes(data)
                with self.assertRaises(ValueError):
                    prepare_disk(source, disk)
                self.assertEqual(disk.read_bytes(), data)

    def test_partial_copy_and_competing_launcher(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary) / "seed.img"
            disk = Path(temporary) / "guest.img"
            source.write_bytes(bytes(512) + b"seed")
            with patch("aarch64_run64.shutil.copyfileobj", side_effect=OSError("full")):
                with self.assertRaises(OSError):
                    prepare_disk(source, disk)
            self.assertEqual(list(source.parent.iterdir()), [source])

            def publish_first(stage: Path, target: Path) -> None:
                self.assertEqual(stage.read_bytes(), source.read_bytes())
                target.write_bytes(bytes(512) + b"user")
                raise FileExistsError

            with patch("aarch64_run64.os.link", side_effect=publish_first):
                prepare_disk(source, disk)
            self.assertEqual(disk.read_bytes(), bytes(512) + b"user")

    def test_child_fault_must_match_exec_and_surviving_parent(self) -> None:
        frame = ("session: EXEC\n\nEL0 FAULT ESR=0x0000000092000006 FAR=0x0000000000000000\n"
                 "ELR=0x0000000000401138 SPSR=0x0000000060000000 SP=0x00000001002ffdc0\n")
        values = [f"X{i}={i:#018x}" for i in range(31)]
        frame += "".join(" ".join(values[i:i + 4]) + "\n" for i in range(0, 31, 4))
        text = frame + "session 1: PASS\n"
        check_child(text, 1)
        for bad in (frame, frame + text, text.replace("9200", "8200"),
                    text.replace("FAR=0x0", "FAR=0x1"), text.replace("X30", "X31"),
                    text.replace("1: PASS", "2: PASS"), text.replace("EL0 FAULT", "EL1 PANIC")):
            with self.assertRaises(AssertionError):
                check_child(bad, 1)

    def test_only_guest_poweroff_counts(self) -> None:
        def event(guest: bool, reason: str) -> bytes:
            return json.dumps({"event": "SHUTDOWN", "data": {
                "guest": guest, "reason": reason}}).encode()

        shutdown = event(True, "guest-shutdown")
        self.assertTrue(guest_poweroff([b'{"return":{}}', shutdown]))
        for events in ([], [event(False, "host-qmp-quit")], [event(False, "host-signal")],
                       [event(True, "guest-reset")], [event(False, "guest-shutdown")],
                       [shutdown, shutdown]):
            self.assertFalse(guest_poweroff(events))
