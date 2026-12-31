"""Check the virt production login on PL011 and on the actual ramfb display."""
from __future__ import annotations

import argparse
import shutil
import subprocess
import tempfile
from pathlib import Path

from aarch64_boot64 import LOGIN_FAILED, PROMPT, boot
from aarch64_storage64 import CONSOLE, EXT2, FONT, MOUNTS, READY, drive

BLACK = bytes(3)
WHITE = b"\xff\xff\xff"
BLUE = b"\x00\x00\x84"
HEADER = b"P6\n1024 768\n255\n"


def check_screen(ppm: bytes, missing: bool) -> None:
    if not ppm.startswith(HEADER) or len(ppm) != len(HEADER) + 1024 * 768 * 3:
        raise AssertionError("expected a 1024x768 QMP PPM")

    def pixel(x: int, y: int) -> bytes:
        index = len(HEADER) + (y * 1024 + x) * 3
        return ppm[index:index + 3]

    # Distinguish desktop, active title bar, window bevel, body and footer.
    for x, y, color in ((80, 102, b"\x00\x84\x84"), (100, 110, BLUE), (82, 103, WHITE),
                        (89, 200, BLACK), (646, 589, BLACK), (500, 760, b"\xc6" * 3)):
        if pixel(x, y) != color:
            raise AssertionError(f"unexpected window color at {x},{y}: {pixel(x, y)!r}")

    def glyph(x: int, y: int, rows: str, background: bytes = BLACK) -> None:
        bits = bytes.fromhex(rows)
        width = len(bits) // 2
        for row in range(16):
            for column in range(width):
                index = row * width + column
                ink = bits[index // 8] & (0x80 >> (index % 8))
                if pixel(x + column, y + row) != (WHITE if ink else background):
                    raise AssertionError(f"glyph mismatch at {x + column},{y + row}")

    # Fixed 16x16 reference masks for 터 in the title and 머 in the banner.
    glyph(105, 106, "0000000c7f0c600c600c600c7f0c607c600c600c600c630c3e0c000c00000000", BLUE)
    glyph(89, 130, "0000000c7f0c630c630c630c630c637c630c630c630c630c3e0c000c00000000")
    if missing:
        # "로" and "실패" must replace the prompt in the third row.
        glyph(89, 162, "000000003ffc000c000c3ffc300030001ffc0180018001807ffe000000000000")
        glyph(185, 162, "00000c0c0c0c0c0c0c0c1e0c330c618c00003ffc000c3ffc30001ffc00000000")
        glyph(201, 162, "000000367f363636363636363636363e36363636363636367f36003600000000")
    else:
        # Ignore the blinking cursor after "~ $ ".
        glyph(89, 162, "00728c00000000000000000000000000")
        glyph(97, 162, "00" * 16)
        glyph(105, 162, "103a56929290503814129292d4b81010")


def remove_init(disk: Path, partition: Path) -> None:
    with disk.open("r+b") as stream:
        stream.seek(EXT2)
        partition.write_bytes(stream.read())
        subprocess.run(["debugfs", "-w", "-R", "rm /bin/init", str(partition)],
                       check=True, timeout=10)
        # debugfs also exits zero on command errors. Verify the directory.
        entries = subprocess.run(["debugfs", "-R", "ls -p /bin", str(partition)],
                                 check=True, capture_output=True, timeout=10).stdout
        if b"/init/" in entries or b"/login/" not in entries:
            raise AssertionError("failed to remove only init")
        subprocess.run(["e2fsck", "-fn", str(partition)], check=True, timeout=30)
        stream.seek(EXT2)
        stream.write(partition.read_bytes())


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--disk", type=Path, required=True)
    args = parser.parse_args()
    subprocess.run([args.qemu, "--version"], check=True, timeout=10)
    with tempfile.TemporaryDirectory(prefix="mowkow-virt-login-") as directory:
        folder = Path(directory)
        disk = folder / "guest.img"
        # Reuse the log to check that the second boot ignores the old prompt.
        serial = folder / "pl011.log"
        for missing in (False, True):
            shutil.copyfile(args.disk, disk)
            if missing:
                remove_init(disk, folder / "root.ext2")
            screen = folder / ("missing.ppm" if missing else "login.ppm")
            lines = boot(args.qemu, args.image, 1024, serial, drive(disk), screen=screen)
            expected = [READY, MOUNTS, FONT, *CONSOLE, LOGIN_FAILED if missing else PROMPT]
            if lines[1:2] == ["destructive boot tests=enabled"]:
                expected.insert(1, lines[1])
            if lines != expected:
                raise AssertionError(f"unexpected login output: {lines!r}")
            check_screen(screen.read_bytes(), missing)
    print("QEMU virt ramfb colors, Hangul, shell prompt and missing init: PASS")


if __name__ == "__main__":
    main()
