"""FAT32 to ext2 migration: exact copies, refusals, and retry after failure."""
from __future__ import annotations

import hashlib
import json
import struct
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "64bit" / "tools"))

import migrate_fat64 as migrate  # noqa: E402
import mkfat32_64 as layout  # noqa: E402

MBR = b"M" * 446 + bytes(64) + b"\x55\xaa"
FAT = (layout.PARTITION_LBA + layout.RESERVED_SECTORS) * layout.SECTOR_SIZE
FAT_BYTES = layout.SECTORS_PER_FAT * layout.SECTOR_SIZE
DATA = (layout.PARTITION_LBA + layout.DATA_LBA) * layout.SECTOR_SIZE
LONG = "한글 메모 😀.txt"


def boot_sector() -> bytes:
    """The BPB fields a FAT32 reader needs."""
    sector = bytearray(layout.SECTOR_SIZE)
    struct.pack_into("<HBHB", sector, 11, layout.SECTOR_SIZE, layout.SECTORS_PER_CLUSTER,
                     layout.RESERVED_SECTORS, layout.FAT_COUNT)
    struct.pack_into("<BHHHII", sector, 21, 0xF8, 0, 63, 255, layout.PARTITION_LBA,
                     layout.TOTAL_SECTORS)
    struct.pack_into("<IHHIHH", sector, 36, layout.SECTORS_PER_FAT, 0, 0, layout.ROOT_CLUSTER,
                     layout.FSINFO_LBA, layout.BACKUP_BOOT_LBA)
    sector[82:90] = b"FAT32   "
    sector[510:] = b"\x55\xaa"
    return bytes(sector)


class MigrateTest(unittest.TestCase):
    def setUp(self) -> None:
        temporary = tempfile.TemporaryDirectory(prefix="migrate64-")
        self.addCleanup(temporary.cleanup)
        self.folder = Path(temporary.name)
        self.output = self.folder / "out.img"
        self.source = self.image("source", {"SAME.TXT": b"same", "OLD.TXT": b"old",
                                            LONG: b"k" * 1500, "empty": b""})
        self.base = self.image("base", {"SAME.TXT": b"same", "OLD.TXT": b"new"})

    def image(self, name: str, files: dict[str, bytes], root: Path | None = None) -> Path:
        path = self.folder / f"{name}.img"
        payload = self.folder / "payload"
        payload.mkdir(exist_ok=True)
        specs = []
        for index, (target, data) in enumerate(files.items()):
            (payload / f"{name}{index}").write_bytes(data)
            specs.append(f"{target}={payload / f'{name}{index}'}")
        layout.build(path, MBR, boot_sector(), b"", b"", b"", specs, root)
        return path

    def run_tool(self, log: Path | None = None) -> dict[str, object]:
        return migrate.migrate(self.source, self.base, self.output, log)

    def refuse(self, message: str, log: Path | None = None) -> None:
        """A refusal keeps the source and leaves nothing beside it."""
        before = self.source.read_bytes()
        names = {path.name for path in self.folder.iterdir()}
        with self.assertRaisesRegex(migrate.MigrationError, message):
            self.run_tool(log)
        self.assertEqual(self.source.read_bytes(), before)
        self.assertEqual({path.name for path in self.folder.iterdir()}, names)

    def corrupt(self, *changes: tuple[int, bytes]) -> None:
        image = bytearray(self.source.read_bytes())
        for offset, data in changes:
            image[offset:offset + len(data)] = data
        self.source.write_bytes(image)

    def entry(self, name: bytes) -> int:
        """Byte offset of a short root entry; the root is the first data cluster."""
        image = self.source.read_bytes()
        offset = image.index(name.ljust(11), DATA)
        self.assertEqual((offset - DATA) % 32, 0)
        return offset

    def set_fat(self, cluster: int, value: int) -> None:
        self.corrupt(*((FAT + copy * FAT_BYTES + cluster * 4, struct.pack("<I", value))
                       for copy in range(layout.FAT_COUNT)))

    def first_cluster(self, name: bytes) -> int:
        return struct.unpack_from("<H", self.source.read_bytes(), self.entry(name) + 26)[0]

    def test_copies_changed_files_and_records_all(self) -> None:
        # mtools cannot write names beyond the BMP.
        nested = "docs/깊은 메모.txt"
        device = layout.mtools_image(self.source)
        (self.folder / "note").write_bytes(b"deep")
        subprocess.run(["mmd", "-i", device, "::docs", "::void"], check=True)
        subprocess.run(["mcopy", "-i", device, str(self.folder / "note"), f"::{nested}"],
                       check=True,
                       env={"LC_ALL": "C.UTF-8", "PATH": "/usr/bin:/bin"})
        before = hashlib.sha256(self.source.read_bytes()).hexdigest()
        manifest = self.run_tool()
        self.assertEqual(hashlib.sha256(self.source.read_bytes()).hexdigest(), before)
        self.assertEqual(json.loads((self.folder / "out.img.manifest.json").read_text("utf-8")),
                         manifest)
        self.assertEqual(manifest["source_sha256"], before)
        image = self.output.read_bytes()
        self.assertEqual(manifest["image_sha256"], hashlib.sha256(image).hexdigest())
        places = {record["path"]: record["destination"] for record in manifest["files"]}
        self.assertEqual(places["SAME.TXT"], "/boot/SAME.TXT")
        self.assertEqual(places["OLD.TXT"], "/home/OLD.TXT")
        self.assertEqual(places[nested], f"/home/{nested}")
        directories, files = migrate.ext2_tree(migrate.ext2_bytes(image))
        self.assertEqual(files, {"home/OLD.TXT": b"old", f"home/{LONG}": b"k" * 1500,
                                 "home/empty": b"", f"home/{nested}": b"deep"})
        self.assertEqual(directories, {*layout.EXT2_DIRECTORIES, "home/docs", "home/void"})
        # Everything before ext2 is the new image's own.
        start = layout.EXT2_PARTITION_LBA * layout.SECTOR_SIZE
        self.assertEqual(image[:start], self.base.read_bytes()[:start])

    def test_keeps_the_new_system(self) -> None:
        root = self.folder / "system"
        for name, mode in (("bin", 0o755), ("etc", 0o755), ("home", 0o755), ("home/me", 0o700)):
            (root / name).mkdir(parents=True)
            (root / name).chmod(mode)
        for name, text, mode in (("bin/sh", "sh", 0o755), ("etc/shadow", "secret", 0o600),
                                 ("etc/passwd", "me:x:1000:1000::/home/me:/bin/sh\n", 0o644)):
            (root / name).write_text(text)
            (root / name).chmod(mode)
        self.base = self.image("system", {"SAME.TXT": b"same"}, root)
        self.run_tool()
        directories, files = migrate.ext2_tree(migrate.ext2_bytes(self.output.read_bytes()))
        self.assertEqual({name: files[name] for name in ("bin/sh", "etc/shadow", "home/OLD.TXT")},
                         {"bin/sh": b"sh", "etc/shadow": b"secret", "home/OLD.TXT": b"old"})
        self.assertIn("home/me", directories)
        partition = self.folder / "ext2.img"
        partition.write_bytes(migrate.ext2_bytes(self.output.read_bytes()))
        for name, mode, owner in (("/bin/sh", "0755", 0), ("/etc/shadow", "0600", 0),
                                  ("/home", "0755", 0), ("/home/me", "0700", 1000),
                                  ("/home/OLD.TXT", "0644", 0)):
            text = subprocess.run(["debugfs", "-R", f"stat {name}", str(partition)],
                                  capture_output=True, text=True, check=True).stdout
            self.assertRegex(text, rf"Mode:  {mode}[^U]*User: +{owner} ", name)
        # A file where the new system has a directory.
        self.output.unlink()
        self.source = self.image("clash", {"me": b"x"})
        self.refuse("/home과 충돌")

    def test_refuses_existing_output_and_used_ext2(self) -> None:
        self.output.write_bytes(b"keep")
        self.refuse("출력이 이미 있습니다")
        self.assertEqual(self.output.read_bytes(), b"keep")
        self.output.unlink()
        root = self.folder / "root"
        (root / "home").mkdir(parents=True)
        (root / "home" / "mine").write_bytes(b"x")
        self.source = self.image("used", {}, root)
        self.refuse("원본의 ext2에 이미 파일이")

    def test_refuses_damaged_fat(self) -> None:
        pristine = self.source.read_bytes()
        long_entry = self.entry(b"SAME    TXT") + 2 * 32
        old = self.first_cluster(b"OLD     TXT")
        cases = {
            "cycle": ("체인이 손상", lambda: self.set_fat(old, old)),
            "cross-link": ("체인이 손상", lambda: self.corrupt(
                (self.entry(b"OLD     TXT") + 26,
                 struct.pack("<H", self.first_cluster(b"SAME    TXT"))))),
            "free cluster": ("체인이 손상", lambda: self.set_fat(old, 0)),
            "short file": ("크기보다 짧", lambda: self.corrupt(
                (self.entry(b"OLD     TXT") + 28, struct.pack("<I", 513)))),
            "copies": ("사본이 서로", lambda: self.corrupt((FAT + old * 4, bytes(4)))),
            "long name": ("긴 이름이 손상", lambda: self.corrupt((long_entry + 13, b"\0"))),
            "code page": ("정확히 옮길 수", lambda: self.corrupt(
                (self.entry(b"OLD     TXT"), b"\xb0"))),
            "collision": ("이름이 충돌", lambda: self.corrupt(
                (self.entry(b"OLD     TXT"), b"SAME"))),
            "year 2038": ("2038", lambda: self.corrupt(
                (self.entry(b"OLD     TXT") + 24, struct.pack("<H", 100 << 9 | 1 << 5 | 1)))),
            "signature": ("서명", lambda: self.corrupt((510, b"\0"))),
        }
        for name, (message, damage) in cases.items():
            with self.subTest(name):
                self.source.write_bytes(pristine)
                damage()
                self.refuse(message)

    def test_failed_boot_publishes_nothing_and_retry_succeeds(self) -> None:
        log = self.folder / "serial"
        with patch.object(migrate, "boot_check",
                          side_effect=[None, migrate.MigrationError("boot")]) as boot:
            self.refuse("boot", log)
            self.assertEqual([call.args[1] for call in boot.call_args_list], [False, True])

        def lose_file(image: Path, ahci: bool, serial: Path) -> None:
            data = bytearray(image.read_bytes())
            data[layout.EXT2_PARTITION_LBA * layout.SECTOR_SIZE:] = layout.ext2_partition(None)
            image.write_bytes(data)

        with patch.object(migrate, "boot_check", side_effect=lose_file):
            self.refuse("부팅 뒤", log)
        with patch.object(migrate, "boot_check"):
            self.run_tool(log)
        self.assertTrue(self.output.exists())


if __name__ == "__main__":
    unittest.main()
