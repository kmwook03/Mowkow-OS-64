#!/usr/bin/env python3
"""Move the files of an existing FAT32 image into a new ext2-root image.

The source is only read. Its files go to /home on the ext2 partition of a copy
of a freshly built image, byte for byte under their VFAT names; a file whose
name and bytes the new image already ships in /boot is recorded, not copied.
The output appears by one rename, after e2fsck, a full readback and a boot and
shutdown on IDE, then AHCI; until then any failure leaves no output, and a retry
starts over. OUTPUT.manifest.json lists every source file.
"""
from __future__ import annotations

import argparse
import datetime
import hashlib
import json
import os
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path

import mkfat32_64 as layout

SECTOR = layout.SECTOR_SIZE
FAT_TYPES = (0x0B, 0x0C)
DESTINATION = "home"
NAME_MAX = 255
# ext2 inodes here hold signed 32-bit seconds.
TIME_MAX = 0x7FFFFFFF


class MigrationError(Exception):
    """The migration stopped; the source is untouched and nothing was published."""


def partitions(image: bytes) -> list[tuple[int, int, int]]:
    """(type, first byte, end byte) of each MBR entry; a FAT boot sector at LBA 0
    is one partition covering the image."""
    if len(image) < SECTOR or image[510:512] != b"\x55\xaa":
        raise MigrationError("부트 섹터 서명이 없습니다")
    if image[82:85] == b"FAT":
        return [(FAT_TYPES[0], 0, len(image))]
    found = []
    for offset in range(446, 510, 16):
        kind = image[offset + 4]
        start, count = struct.unpack_from("<II", image, offset + 8)
        if kind == 0:
            continue
        if start == 0 or count == 0 or (start + count) * SECTOR > len(image):
            raise MigrationError("파티션이 이미지 범위를 벗어납니다")
        found.append((kind, start * SECTOR, (start + count) * SECTOR))
    return found


def fat_time(date: int, time: int) -> int:
    """FAT stamps carry no zone; read them as UTC, as the kernel does."""
    try:
        stamp = datetime.datetime(1980 + (date >> 9), (date >> 5) & 15, date & 31,
                                  time >> 11, (time >> 5) & 63, (time & 31) * 2,
                                  tzinfo=datetime.timezone.utc)
    except ValueError:
        return 0
    seconds = int(stamp.timestamp())
    if seconds > TIME_MAX:
        raise MigrationError("ext2가 저장할 수 없는 2038년 이후 시각이 있습니다")
    return seconds


class FatReader:
    """Strict FAT32 reader: anything it cannot reproduce exactly is an error."""

    def __init__(self, image: bytes) -> None:
        volumes = [entry for entry in partitions(image) if entry[0] in FAT_TYPES]
        if len(volumes) != 1:
            raise MigrationError(f"FAT32 파티션이 하나여야 합니다: {len(volumes)}개")
        self.data = memoryview(image)[volumes[0][1]:volumes[0][2]]
        boot = self.data[:SECTOR]
        sector, per_cluster, reserved, copies = struct.unpack_from("<HBHB", boot, 11)
        total, fat_sectors = struct.unpack_from("<II", boot, 32)
        self.root = struct.unpack_from("<I", boot, 44)[0]
        self.start = (reserved + copies * fat_sectors) * SECTOR
        if (boot[82:87] != b"FAT32" or sector != SECTOR or per_cluster == 0 or
                per_cluster & (per_cluster - 1) or reserved == 0 or copies == 0 or
                fat_sectors == 0 or total * SECTOR > len(self.data) or
                self.start >= total * SECTOR):
            raise MigrationError("지원하지 않거나 손상된 FAT32 볼륨입니다")
        self.cluster_bytes = per_cluster * SECTOR
        self.limit = (total * SECTOR - self.start) // self.cluster_bytes + 2
        size = fat_sectors * SECTOR
        if self.limit * 4 > size:
            raise MigrationError("FAT가 데이터 영역보다 작습니다")
        fats = [self.data[reserved * SECTOR + i * size:][:self.limit * 4] for i in range(copies)]
        # Entries 0 and 1 hold volume flags; only the chains must agree.
        if any(fat[8:] != fats[0][8:] for fat in fats):
            raise MigrationError("FAT 사본이 서로 다릅니다. 복제본을 fsck로 검사하세요")
        self.fat = struct.unpack(f"<{self.limit}I", fats[0])
        self.used: set[int] = set()

    def chain(self, first: int, path: str) -> bytes:
        """All bytes of a chain. A cluster belongs to one chain, so a cycle or
        a cross-link ends here too."""
        parts = []
        cluster = first
        while cluster < 0x0FFFFFF8:
            if cluster < 2 or cluster >= self.limit or cluster in self.used:
                raise MigrationError(f"클러스터 체인이 손상되었습니다: {path}")
            self.used.add(cluster)
            offset = self.start + (cluster - 2) * self.cluster_bytes
            parts.append(self.data[offset:offset + self.cluster_bytes])
            cluster = self.fat[cluster] & 0x0FFFFFFF
        return b"".join(parts)

    def tree(self) -> tuple[list[str], dict[str, tuple[bytes, int]]]:
        """Directories, parents first, and files as path -> (bytes, mtime)."""
        directories: list[str] = []
        files: dict[str, tuple[bytes, int]] = {}
        pending = [("", self.root)]
        while pending:
            prefix, first = pending.pop()
            folded: set[str] = set()
            for name, entry in self.entries(self.chain(first, prefix or "/"), prefix):
                path = prefix + name
                if layout.ascii_fold(name) in folded:
                    raise MigrationError(f"이름이 충돌합니다: {path}")
                folded.add(layout.ascii_fold(name))
                high, time, date, low, size = struct.unpack_from("<HHHHI", entry, 20)
                cluster = (high << 16 | low) & 0x0FFFFFFF
                if entry[11] & 0x10:
                    directories.append(path)
                    pending.append((path + "/", cluster))
                    continue
                data = b"" if cluster == 0 else self.chain(cluster, path)
                if len(data) < size:
                    raise MigrationError(f"파일이 크기보다 짧습니다: {path}")
                files[path] = (data[:size], fat_time(date, time))
        return directories, files

    def entries(self, table: bytes, prefix: str) -> list[tuple[str, bytes]]:
        found = []
        long: list[bytes] = []
        for offset in range(0, len(table), 32):
            entry = table[offset:offset + 32]
            if entry[0] == 0:
                break
            if entry[0] == 0xE5:
                long = []
            elif entry[11] & 0x3F == layout.LFN_ATTR:
                long.append(entry)
            elif entry[11] & 0x08 or entry[:11] in (b".          ", b"..         "):
                long = []
            else:
                found.append((self.name(entry, long, prefix), entry))
                long = []
        return found

    @staticmethod
    def name(entry: bytes, long: list[bytes], prefix: str) -> str:
        where = prefix + entry[:11].decode("latin-1")
        if long:
            order = list(range(len(long), 0, -1))
            order[0] |= layout.LFN_LAST
            if ([part[0] for part in long] != order or
                    any(part[13] != layout.short_checksum(entry[:11]) for part in long)):
                raise MigrationError(f"긴 이름이 손상되었습니다: {where}")
            units = b"".join(part[1:11] + part[14:26] + part[28:32] for part in reversed(long))
            length = next((i for i in range(0, len(units), 2) if units[i:i + 2] == b"\0\0"),
                          len(units))
            try:
                name = units[:length].decode("utf-16-le")
            except UnicodeDecodeError as error:
                raise MigrationError(f"이름이 올바른 UTF-16이 아닙니다: {where}") from error
        else:
            # The OEM code page of other bytes is unknown, so they have no exact name.
            if any(byte < 0x20 or byte > 0x7E for byte in entry[:11]):
                raise MigrationError(f"짧은 이름을 정확히 옮길 수 없습니다: {where}")
            name = layout.short_name_text(entry[:11], entry[12])
        if (name in ("", ".", "..") or "/" in name or "\0" in name or
                len(name.encode("utf-8")) > NAME_MAX):
            raise MigrationError(f"지원하지 않는 이름입니다: {prefix}{name!r}")
        return name


def host_tree(root: Path) -> tuple[set[str], dict[str, bytes]]:
    """Relative directories and file contents of a host directory."""
    directories, files = set(), {}
    for path in root.rglob("*"):
        name = path.relative_to(root).as_posix()
        if path.is_dir() and not path.is_symlink():
            directories.add(name)
        else:
            files[name] = b"" if path.is_symlink() else path.read_bytes()
    return directories, files


def extract_ext2(partition: bytes, output: Path) -> None:
    """Everything in an ext2 partition but lost+found, with modes, by debugfs."""
    with tempfile.TemporaryDirectory(prefix="mowkow-migrate-") as temporary:
        image = Path(temporary) / "ext2.img"
        image.write_bytes(partition)
        # rdump cannot give the files their owners back; the builder does.
        subprocess.run(["debugfs", "-R", f"rdump / {output}", str(image)],
                       check=True, capture_output=True, timeout=60)
    (output / "lost+found").rmdir()


def ext2_tree(partition: bytes) -> tuple[set[str], dict[str, bytes]]:
    with tempfile.TemporaryDirectory(prefix="mowkow-migrate-") as temporary:
        extract_ext2(partition, Path(temporary))
        return host_tree(Path(temporary))


def ext2_bytes(image: bytes) -> bytes:
    start = layout.EXT2_PARTITION_LBA * SECTOR
    return bytes(image[start:start + layout.EXT2_SECTORS * SECTOR])


def require_unused_ext2(image: bytes) -> None:
    """Refuse to drop files an ext2 partition already holds."""
    for kind, start, end in partitions(image):
        if kind == layout.EXT2_PARTITION_TYPE:
            directories, files = ext2_tree(image[start:end])
            extra = sorted(directories - set(layout.EXT2_DIRECTORIES)) + sorted(files)
            if extra:
                raise MigrationError(f"원본의 ext2에 이미 파일이 있습니다: {extra[0]}")


def boot_check(image: Path, ahci: bool, log: Path) -> None:
    """Boot a disposable image to the prompt with every mount, and shut it down."""
    # QEMU helpers are needed only here, so parsing stays usable without them.
    from shutdown_regression64 import ShutdownConsole

    class LoginConsole(ShutdownConsole):
        boot_prompt = "~ $ "

    with LoginConsole(str(image), ahci, str(log)) as console:
        if "not mounted" in console.text():
            raise MigrationError(f"부팅 중 마운트에 실패했습니다: {log}")
        console.shutdown("shutdown")


def migrate(source: Path, base: Path, output: Path, log: Path | None) -> dict[str, object]:
    """Build `output`; `log` is a serial-log prefix, or None to skip the boots."""
    if output.exists() or output.is_symlink():
        raise MigrationError(f"출력이 이미 있습니다: {output}")
    original = source.read_bytes()
    digest = hashlib.sha256(original).hexdigest()
    require_unused_ext2(original)
    directories, files = FatReader(original).tree()
    image = bytearray(base.read_bytes())
    if len(image) != layout.DISK_SECTORS * SECTOR:
        raise MigrationError("새 이미지의 크기가 현재 배치와 다릅니다")
    shipped = FatReader(bytes(image)).tree()[1]

    # Image builders leave empty mount points in the FAT root; they are not data.
    directories = [name for name in directories if name not in ("tmp", "mnt", "dev") or
                   any(path.startswith(name + "/") for path in [*directories, *files])]
    moved = {path: data for path, (data, _) in files.items()
             if path not in shipped or shipped[path][0] != data}
    records = [{"path": path, "size": len(data), "sha256": hashlib.sha256(data).hexdigest(),
                "destination": f"/{DESTINATION if path in moved else 'boot'}/{path}"}
               for path, (data, _) in sorted(files.items())]
    with tempfile.TemporaryDirectory(prefix=f".{output.name}.migrate-",
                                     dir=output.parent) as temporary:
        root = Path(temporary) / "root"
        home = root / DESTINATION
        root.mkdir()
        # The new system's own programs and settings stay.
        extract_ext2(ext2_bytes(image), root)
        system = host_tree(root)
        expected = (system[0] | {f"{DESTINATION}/{name}" for name in directories},
                    system[1] | {f"{DESTINATION}/{path}": data for path, data in moved.items()})
        if set(expected[0]) & set(expected[1]):
            raise MigrationError("이름이 새 이미지의 /home과 충돌합니다")
        created = [name for name in directories if not (home / name).is_dir()]
        for name in created:
            (home / name).mkdir()
        for path, data in moved.items():
            (home / path).write_bytes(data)
            (home / path).chmod(0o644)
            os.utime(home / path, (files[path][1],) * 2)
        for name in created:
            (home / name).chmod(0o755)
        image[layout.EXT2_PARTITION_LBA * SECTOR:] = layout.ext2_partition(root)
        staged = Path(temporary) / "staged.img"
        staged.write_bytes(image)
        layout.verify_ext2(staged, "clean")
        if ext2_tree(ext2_bytes(image)) != expected:
            raise MigrationError("새 ext2의 내용이 원본과 다릅니다")
        # One copy for both, so the second boot also follows a clean shutdown.
        booted = Path(temporary) / "booted.img"
        shutil.copyfile(staged, booted)
        for ahci in (False, True) if log is not None else ():
            kind = "ahci" if ahci else "ide"
            boot_check(booted, ahci, Path(f"{log}-{kind}.log"))
            layout.verify_ext2(booted, "clean")
            if ext2_tree(ext2_bytes(booted.read_bytes())) != expected:
                raise MigrationError(f"부팅 뒤 ext2의 내용이 달라졌습니다: {kind}")
        if hashlib.sha256(source.read_bytes()).hexdigest() != digest:
            raise MigrationError("이관 중에 원본이 바뀌었습니다")
        manifest = {"source": source.name, "source_sha256": digest, "image": output.name,
                    "image_sha256": hashlib.sha256(image).hexdigest(), "files": records}
        # The manifest goes first: alone it claims nothing, while the image's
        # appearance is what marks success.
        draft = Path(temporary) / "manifest.json"
        draft.write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n",
                         encoding="utf-8")
        os.replace(draft, Path(f"{output}.manifest.json"))
        layout.publish_image(output, image)
    return manifest


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("source", type=Path, help="existing FAT32 image, not in use")
    parser.add_argument("output", type=Path, help="new image; must not exist")
    parser.add_argument("--base", type=Path, default=Path("img64/mowkow64.img"),
                        help="freshly built image (default: %(default)s)")
    parser.add_argument("--log", type=Path, help="serial log prefix (default: under /tmp)")
    args = parser.parse_args()
    log = args.log or Path(tempfile.mkdtemp(prefix="mowkow-migrate64-")) / "serial"
    try:
        manifest = migrate(args.source, args.base, args.output, log)
    except (MigrationError, AssertionError, OSError, subprocess.SubprocessError) as error:
        raise SystemExit(f"이관 실패(원본 보존, 새 출력 없음): {error}") from error
    records = manifest["files"]
    assert isinstance(records, list)
    copied = sum(record["destination"].startswith(f"/{DESTINATION}/") for record in records)
    print(f"이관 완료: {args.output} (/{DESTINATION}로 {copied}개, "
          f"/boot와 같아 건너뜀 {len(records) - copied}개)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
