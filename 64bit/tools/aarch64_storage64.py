"""Verify an AArch64 disk, then exercise virtio-blk on disposable copies."""
from __future__ import annotations

import argparse
import json
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

import mkfat32_64 as layout
from aarch64_boot64 import PROMPT, boot

EXT2 = layout.EXT2_PARTITION_LBA * layout.SECTOR_SIZE
READY = "virt: virtio-blk ready"
MOUNTS = "virt: ext2 / FAT32 /boot tmpfs /tmp devfs /dev OK"
FONT = "virt: /boot/H04.FNT OK"
CONSOLE = ["virt: ramfb ready", "virt: keyboard ready", "virt: mouse ready",
           "머꼬 OS AArch64 콘솔",
           "한글 입력이 기본입니다. Shift+Space로 영어 입력으로 전환합니다."]
REJECTED = "virt: rejected UNIX mounts or font"


def check_disk(disk: Path, root: Path, font: Path) -> None:
    with disk.open("rb") as stream:
        mbr = stream.read(512)
        if (mbr[:446] != bytes(446) or mbr[510:] != b"\x55\xaa" or
                struct.unpack_from("<B3xB3xII", mbr, 446) != (0, 12, 2048, 131072) or
                struct.unpack_from("<B3xB3xII", mbr, 462) != (0, 131, 133120, 65536) or
                disk.stat().st_size != 97 * 1024 * 1024):
            raise AssertionError("unexpected virt disk layout")
        stream.seek(EXT2)
        if stream.read() != root.read_bytes():
            raise AssertionError("disk does not contain the selected ext2 image")
    data = subprocess.run(["mtype", "-i", layout.mtools_image(disk), "::H04.FNT"],
                          capture_output=True, check=True, timeout=10).stdout
    if data != font.read_bytes():
        raise AssertionError("FAT font mismatch")
    init = layout.verify_ext2(disk, "clean", ("/bin/init",))["/bin/init"]
    if len(init) < 64 or init[:7] != b"\x7fELF\x02\x01\x01" or init[18:20] != b"\xb7\x00":
        raise AssertionError("expected ELF64 little-endian AArch64 /bin/init")
    print("MBR, FAT font, ext2 identity, e2fsck and AArch64 init: PASS")


def drive(path: Path, fault: str = "") -> tuple[str, ...]:
    # Match the disk and media nodes used by FaultConsole for live blkdebug.
    media = {"driver": "file", "node-name": "media", "filename": str(path)}
    if fault:
        rule = {"event": "none", "iotype": fault, "errno": 5, "once": False}
        media = {"driver": "blkdebug", "image": media, "inject-error": [rule]}
    disk = {"driver": "raw", "node-name": "disk", "file": media}
    return "-blockdev", json.dumps(disk), "-device", "virtio-blk-device,drive=disk"


def check_guest(qemu: str, image: Path, disk: Path, folder: Path, destructive: bool) -> None:
    boot(qemu, image, 1024, folder / "missing.log")
    copy = folder / "guest.img"
    shutil.copyfile(disk, copy)
    lines = boot(qemu, image, 1024, folder / "disk.log", drive(copy))
    expected = [READY, MOUNTS, FONT, *CONSOLE, PROMPT]
    if destructive:
        expected.insert(1, "destructive boot tests=enabled")
        payload = subprocess.run(["mtype", "-i", layout.mtools_image(copy), "::M4TEST.TXT"],
                                 capture_output=True, check=True, timeout=10).stdout
        if payload != b"Mowkow OS M4 SDHCI write smoke\n":
            raise AssertionError("FAT write probe did not persist")
    if lines != expected:
        raise AssertionError(f"disk boot failed: {lines!r}")
    # A writable mount writes the dirty mark and flushes it. QMP quit is
    # intentionally not guest shutdown, so only the copy should be dirty.
    layout.verify_ext2(copy, "not clean")

    with copy.open("r+b") as stream:
        stream.seek(462)
        stream.write(bytes(16))
    lines = boot(qemu, image, 1024, folder / "fat.log", drive(copy))
    if lines != [READY, "virt: ext2 root mount failed", REJECTED]:
        raise AssertionError(f"FAT-only boot did not fail at ext2: {lines!r}")

    for fault in ("read", "write", "flush"):
        shutil.copyfile(disk, copy)
        lines = boot(qemu, image, 1024, folder / f"{fault}.log", drive(copy, fault))
        diagnostic = f"[poll] virtio-blk {fault} request status@"
        if (not any(line.startswith(diagnostic) for line in lines) or PROMPT in lines or
                lines[-1] not in (REJECTED, "virt: rejected virtio-blk I/O")):
            raise AssertionError(f"unexpected {fault} failure: {lines!r}")
    print("QEMU virt mounts, missing disk, FAT-only and read/write/flush errors: PASS")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--destructive", action="store_true")
    for name in ("image", "disk", "root", "font"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    args = parser.parse_args()
    subprocess.run([args.qemu, "--version"], check=True, timeout=10)
    check_disk(args.disk, args.root, args.font)
    with tempfile.TemporaryDirectory(prefix="mowkow-virt-disk-") as directory:
        check_guest(args.qemu, args.image, args.disk, Path(directory), args.destructive)


if __name__ == "__main__":
    main()
