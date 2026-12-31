"""ext2_64.c against real mke2fs images and targeted corruptions."""
from __future__ import annotations

import importlib.util
import os
import re
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SOURCE = ROOT / "64bit" / "src64"
SPEC = importlib.util.spec_from_file_location("mkfat32_64",
                                              ROOT / "64bit" / "tools" / "mkfat32_64.py")
BUILDER = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(BUILDER)
SUPER = 1024


def debugfs(image: Path, request: str) -> str:
    return subprocess.run(["debugfs", "-R", request, str(image)], capture_output=True,
                          text=True, check=True).stdout


@unittest.skipUnless(shutil.which("mke2fs") and shutil.which("debugfs"), "needs e2fsprogs")
class Ext2Test(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.folder = Path(tempfile.mkdtemp(prefix="ext2-64-"))
        tree = cls.folder / "tree"
        (tree / "dir").mkdir(parents=True)
        (tree / "hello.txt").write_bytes(b"hello\n")
        (tree / "dir" / "note.txt").write_bytes(b"ext2\n")
        (tree / "big.bin").write_bytes(bytes((i * 7) & 255 for i in range(70000)))
        with (tree / "sparse.bin").open("wb") as stream:
            stream.seek(6 << 20)
            stream.write(b"deep")
            stream.truncate(8 << 20)
        os.symlink("hello.txt", tree / "link")
        cls.image = cls.folder / "ext2.img"
        cls.image.write_bytes(BUILDER.ext2_partition(tree))
        cls.executable = cls.folder / "ext2_64_host"
        subprocess.run(
            [os.environ.get("HOST_CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
             "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
             "-idirafter", str(SOURCE / "include"),
             str(ROOT / "64bit" / "tests" / "ext2_64_host.c"),
             str(SOURCE / "kernel" / "ext2_64.c"), str(SOURCE / "kernel" / "vfs64.c"),
             str(SOURCE / "kernel" / "vfs_path64.c"), str(SOURCE / "lib" / "utf864.c"),
             "-o", str(cls.executable)],
            check=True, cwd=ROOT)

    @classmethod
    def tearDownClass(cls) -> None:
        shutil.rmtree(cls.folder)

    def run_case(self, case: str, patches: list[tuple[int, bytes]] = ()) -> Path:
        """Run CASE on a patched copy; return the image the fixture wrote back."""
        image = self.folder / "case.img"
        data = bytearray(self.image.read_bytes())
        for offset, value in patches:
            data[offset:offset + len(value)] = value
        image.write_bytes(data)
        # A walk that loses its bound hangs instead of failing.
        result = subprocess.run([str(self.executable), str(image), case],
                                capture_output=True, text=True, timeout=20)
        self.unreached = result.stdout == "unreached\n"
        self.assertEqual(result.returncode, 0, case + "\n" + result.stderr)
        return image

    def block_of(self, request: str, pattern: str) -> int:
        return int(re.search(pattern, debugfs(self.image, request)).group(1))

    def test_valid_tree(self) -> None:
        self.run_case("valid")

    def test_exec_reuses_clean_blocks_and_observes_writes(self) -> None:
        for case in ("exec", "exec-nomem"):
            with self.subTest(case=case):
                image = self.run_case(case)
                self.assertEqual(debugfs(image, "cat /hello.txt"), "Hello\n")

    def test_unclean_volume_mounts_read_only_and_untouched(self) -> None:
        patch = [(SUPER + 58, struct.pack("<H", 0))]
        image = self.run_case("readonly", patch)
        expected = bytearray(self.image.read_bytes())
        expected[SUPER + 58:SUPER + 60] = b"\0\0"
        self.assertEqual(image.read_bytes(), bytes(expected))

    def test_failed_flush_stops_writes(self) -> None:
        for shutdown in (0, 1):
            with self.subTest(shutdown=shutdown):
                self.run_case(f"flushfail={shutdown}")

    def test_writes_leave_a_clean_consistent_volume(self) -> None:
        image = self.run_case("write")
        check = subprocess.run(["e2fsck", "-fn", str(image)], capture_output=True, text=True)
        self.assertEqual(check.returncode, 0, check.stdout + check.stderr)
        cat = lambda path: subprocess.run(["debugfs", "-R", "cat " + path, str(image)],
                                          capture_output=True, check=True).stdout
        hello = cat("/hello.txt")
        self.assertEqual((len(hello), hello[:6], hello[4090:]),
                         (4100, b"HELLO\n", b"0123456789"))
        self.assertEqual(cat("/dir/new.txt"),
                         bytes((i * 13 + 1) & 255 for i in range(65536)) +
                         bytes((i * 13 + 1) & 255 for i in range(70000 - 65536)))
        self.assertEqual(cat("/deep.bin"), b"\x11" * 4097 + bytes(10000 - 4097))
        self.assertEqual(cat("/big.bin"), bytes((i * 7) & 255 for i in range(50000)))
        self.assertEqual(cat("/sparse.bin"), bytes((9 << 19) - 2) + b"keep" +
                         bytes((7 << 20) - (9 << 19) - 2))
        self.assertEqual((cat("/dir/note.txt"), cat("/fill.bin"), cat("/dir/x")),
                         (b"", b"", b""))
        self.assertEqual(cat("/" + "^" + "n" * 199), b"^")
        self.assertIn("Filesystem state:         clean",
                      subprocess.run(["dumpe2fs", "-h", str(image)], capture_output=True,
                                     text=True, check=True).stdout)

    def test_name_changes_leave_a_clean_consistent_volume(self) -> None:
        image = self.run_case("names")
        check = subprocess.run(["e2fsck", "-fn", str(image)], capture_output=True, text=True)
        self.assertEqual(check.returncode, 0, check.stdout + check.stderr)
        listing = lambda path: set(re.findall(r"\d+\s+\((\d+)\)\s+(\S+)",
                                              debugfs(image, "ls " + path)))
        names = lambda path: {name for _, name in listing(path)} - {".", ".."}
        # The builder's standard directories stay beside the fixture's names.
        standard = {"bin", "boot", "dev", "etc", "home", "tmp", "usr"}
        self.assertEqual(names("/") - standard,
                         {"lost+found", "dir", "big.bin", "big2", "sparse.bin",
                          "link", "a", "f", "o2"})
        self.assertEqual((names("/a"), names("/f"), names("/dir")), (set(), set(), {"note.txt"}))
        cat = lambda path: subprocess.run(["debugfs", "-R", "cat " + path, str(image)],
                                          capture_output=True, check=True).stdout
        self.assertEqual((cat("/dir/note.txt"), cat("/o2")), (b"hello\n", b"new"))
        self.assertIn("Links: 2", debugfs(image, "stat /big2"))
        self.assertIn("Links: 1", debugfs(image, "stat /dir/note.txt"))

    def test_owners_modes_and_times_reach_the_disk(self) -> None:
        image = self.run_case("owners")
        check = subprocess.run(["e2fsck", "-fn", str(image)], capture_output=True, text=True)
        self.assertEqual(check.returncode, 0, check.stdout + check.stderr)
        for path, mode, uid, gid in (("/open/a", "0040", 70001, 80000),
                                     ("/shared/d", "02700", 70001, 80000),
                                     ("/sticky/b2", "0600", 502, 502),
                                     ("/root", "0100", 0, 0)):
            stat = debugfs(image, "stat " + path)
            self.assertRegex(stat, rf"Mode:\s+{mode}\s")
            self.assertRegex(stat, rf"User:\s+{uid}\s+Group:\s+{gid}\s")
        stat = debugfs(image, "stat /open/a")
        self.assertRegex(stat, r"ctime: 0x0*bb8 ")
        self.assertRegex(stat, r"mtime: 0x0*7d0 ")

    def test_each_failed_name_change_leaves_names_on_live_inodes(self) -> None:
        number = 0
        while number < 200:
            number += 1
            with self.subTest(write=number):
                image = self.run_case("namefail=%d" % number)
                if self.unreached:
                    break
                check = subprocess.run(["e2fsck", "-fn", str(image)], capture_output=True,
                                       text=True)
                self.assertNotIn("ultiply-claimed", check.stdout)
                self.assertNotIn("deleted/unused inode", check.stdout)
                self.assertEqual(image.read_bytes()[SUPER + 58], 2)
        self.assertTrue(self.unreached)
        self.assertGreater(number, 30)

    def test_each_failed_write_turns_the_volume_read_only(self) -> None:
        self.run_case("fail=0")
        number = 0
        # Bounded: a failing case never reports unreached.
        while number < 200:
            number += 1
            with self.subTest(write=number):
                image = self.run_case("fail=%d" % number)
                if self.unreached:
                    break
                # Leaks are fsck's to reclaim; ownership must never be shared.
                check = subprocess.run(["e2fsck", "-fn", str(image)], capture_output=True,
                                       text=True)
                self.assertNotIn("ultiply-claimed", check.stdout)
                self.assertEqual(image.read_bytes()[SUPER + 58], 2)
        # Inode, entry, then data, indirect and count updates were all hit.
        self.assertTrue(self.unreached)
        self.assertGreater(number, 60)

    def test_superblock_outside_the_format_refuses_the_mount(self) -> None:
        cases = [
            ("mount=-22", SUPER + 56, struct.pack("<H", 0x1234)),        # magic
            ("mount=-95", SUPER + 96, struct.pack("<I", 0x42)),          # extents
            ("mount=-95", SUPER + 92, struct.pack("<I", 0x20)),          # dir_index
            ("mount=-95", SUPER + 24, struct.pack("<I", 1)),             # 2 KiB blocks
            ("mount=-95", SUPER + 76, struct.pack("<I", 0)),             # revision 0
            ("mount=-5", SUPER + 32, struct.pack("<I", 16384)),          # per group
            ("mount=-5", SUPER + 0, struct.pack("<I", 8191)),            # inode count
            ("mount=-5", SUPER + 4, struct.pack("<I", 1 << 30)),         # past slice
            ("mount=-5", SUPER + 4, struct.pack("<I", 32768)),           # same groups
            ("mount=-5", 4096 + 8, struct.pack("<I", 1)),                # table on GDT
            ("mount=-5", 4096 + 8, struct.pack("<I", 0xffffff)),         # inode table
        ]
        for case, offset, value in cases:
            with self.subTest(offset=offset):
                self.run_case(case, [(offset, value)])

    def test_bitmaps_that_contradict_ownership_fail_the_volume(self) -> None:
        header = subprocess.run(["dumpe2fs", str(self.image)], capture_output=True,
                                text=True, check=True).stdout
        blocks = int(re.search(r"Block bitmap at (\d+)", header).group(1)) * 4096
        inodes = int(re.search(r"Inode bitmap at (\d+)", header).group(1)) * 4096
        # Block 0 (the superblock) or inode 1 offered as free.
        self.run_case("alloc=-5", [(blocks, b"\xfe")])
        self.run_case("create=-5", [(inodes, b"\xfe")])
        # A block of big.bin already free: freeing it again is corruption.
        first = self.block_of("bmap /big.bin 0", r"(\d+)")
        data = bytearray(self.image.read_bytes()[blocks + first // 8:blocks + first // 8 + 1])
        data[0] &= ~(1 << (first % 8)) & 255
        image = self.run_case("truncate=-5", [(blocks + first // 8, bytes(data))])
        self.assertEqual(image.read_bytes()[SUPER + 58], 2)

    def test_corrupt_records_and_pointers_fail_bounded(self) -> None:
        root = self.block_of("bmap <2> 0", r"(\d+)") * 4096
        for span in (0, 3, 4, 6, 10, 4092, 4100):
            with self.subTest(span=span):
                self.run_case("lookup=-5", [(root + 4, struct.pack("<H", span))])
        # "." claims a 9-byte name in its 12-byte record.
        self.run_case("lookup=-5", [(root + 6, b"\x09")])
        self.run_case("lookup=-5", [(root, struct.pack("<I", 1 << 20))])
        indirect = self.block_of("stat /big.bin", r"\(IND\):(\d+)") * 4096
        self.run_case("read=-5", [(indirect, struct.pack("<I", 0xfffffff0))])
        self.run_case("read=-5", [(indirect, struct.pack("<I", 1))])
        location = re.search(r"located at block (\d+), offset (0x[0-9a-f]+)",
                             debugfs(self.image, "imap /big.bin"))
        inode = int(location.group(1)) * 4096 + int(location.group(2), 16)
        self.run_case("open=-95", [(inode + 40 + 14 * 4, struct.pack("<I", 1))])
        self.run_case("open=-95", [(inode + 108, struct.pack("<I", 1))])
        self.run_case("open=-95", [(inode, struct.pack("<H", 0x6000))])


if __name__ == "__main__":
    unittest.main()
