#!/usr/bin/env python3
"""Build the 64-bit FAT32 boot image.

This file is the single source of truth for the on-disk layout: the Makefile
reads it with --make-vars and passes the values into boot64.asm's BPB and into
the loader's kernel LBA, so the image and the boot sector cannot disagree.

Disk: LBA 0 holds the MBR (mbr64.asm, an active FAT32 LBA partition of type
0x0C at PARTITION_LBA, then an ext2 partition of type 0x83 that mke2fs
formats). The FAT BPB hidden-sector field and the boot stages add the FAT
start, so every LBA below is relative to that partition (64 MiB, 512-byte
sectors, 1 sector per cluster):

    LBA 0            boot sector (FAT32 BPB)
    LBA 1            FSInfo
    LBA 6            backup boot sector
    LBA 7            backup FSInfo
    LBA 8..23        stage 2 loader
    LBA 32..1023     kernel image
    LBA 1024         FAT #1
    LBA 2025         FAT #2
    LBA 3026         data area, cluster 2 = root directory

Stage 2 and the kernel sit in the reserved region, so growing the kernel never
shifts cluster numbering. Virt leaves those sectors and MBR code empty.
Pi 5 instead uses a firmware boot volume formatted with mkfs.fat. Both
AArch64 targets copy an existing root partition byte for byte.
"""
import errno
import os
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

SECTOR_SIZE = 512
# 1 MiB alignment, as partitioning tools use; LBAs 1..2047 stay unused.
PARTITION_LBA = 2048
MBR_PARTITION_TYPE = 0x0C
TOTAL_SECTORS = 131072
RESERVED_SECTORS = 1024
FAT_COUNT = 2
SECTORS_PER_FAT = 1001
SECTORS_PER_CLUSTER = 1
ROOT_CLUSTER = 2
FSINFO_LBA = 1
BACKUP_BOOT_LBA = 6
BACKUP_FSINFO_LBA = 7
STAGE2_LBA = 8
STAGE2_SECTORS = 16
KERNEL_LBA = 32
VOLUME_ID = 0x646B776D
VOLUME_LABEL = b"MOWKOW64   "

FAT32_EOC = 0x0FFFFFFF
FAT_FILE_SIZE_MAX = 0xFFFFFFFF
FD64_LFN_MAX_UNITS = 52
FD64_NAME_MAX = 160
VFAT_FORBIDDEN = set('"*/:<>?\\|')
# no RTC in the image builder or the kernel: same fixed stamp both sides
FIXED_DATE = ((2026 - 1980) << 9) | (1 << 5) | 1
FIXED_TIME = 0


def validate_layout(
    *,
    sector_size: int = SECTOR_SIZE,
    total_sectors: int = TOTAL_SECTORS,
    reserved_sectors: int = RESERVED_SECTORS,
    fat_count: int = FAT_COUNT,
    sectors_per_fat: int = SECTORS_PER_FAT,
    sectors_per_cluster: int = SECTORS_PER_CLUSTER,
    root_cluster: int = ROOT_CLUSTER,
    fsinfo_lba: int = FSINFO_LBA,
    backup_boot_lba: int = BACKUP_BOOT_LBA,
    backup_fsinfo_lba: int = BACKUP_FSINFO_LBA,
    stage2_lba: int = STAGE2_LBA,
    stage2_sectors: int = STAGE2_SECTORS,
    kernel_lba: int = KERNEL_LBA,
) -> None:
    """Reject a layout that the BPB, boot stages, or FAT cannot represent."""
    if sector_size != 512:
        raise ValueError("the boot stages require 512-byte sectors")
    if total_sectors <= 0 or total_sectors > 0xFFFFFFFF:
        raise ValueError("total sector count does not fit the FAT32 BPB")
    if reserved_sectors <= 0 or reserved_sectors > 0xFFFF:
        raise ValueError("reserved sector count does not fit the FAT32 BPB")
    if fat_count <= 0 or fat_count > 0xFF or sectors_per_fat <= 0:
        raise ValueError("invalid FAT geometry")
    if (sectors_per_cluster <= 0 or
            sectors_per_cluster & (sectors_per_cluster - 1)):
        raise ValueError("sectors per cluster must be a power of two")
    metadata_lbas = {0, fsinfo_lba, backup_boot_lba, backup_fsinfo_lba}
    if len(metadata_lbas) != 4 or min(metadata_lbas) < 0:
        raise ValueError("FAT32 boot metadata sectors overlap")
    if backup_fsinfo_lba != backup_boot_lba + fsinfo_lba:
        raise ValueError("backup FSInfo offset does not match the primary")
    if max(metadata_lbas) >= reserved_sectors:
        raise ValueError("FAT32 boot metadata lies outside the reserved area")
    if stage2_sectors <= 0 or stage2_lba <= max(metadata_lbas):
        raise ValueError("stage 2 overlaps FAT32 boot metadata")
    if stage2_lba + stage2_sectors > kernel_lba:
        raise ValueError("stage 2 overlaps the kernel reserved area")
    if kernel_lba < 0 or kernel_lba >= reserved_sectors:
        raise ValueError("kernel lies outside the reserved area")

    data_lba = reserved_sectors + fat_count * sectors_per_fat
    if data_lba >= total_sectors:
        raise ValueError("FAT copies leave no data area")
    cluster_count = (total_sectors - data_lba) // sectors_per_cluster
    # FAT32 needs at least 65525 clusters or host tools treat it as FAT16.
    if cluster_count < 65525:
        raise ValueError("data area is too small for FAT32")
    if root_cluster < 2 or root_cluster >= cluster_count + 2:
        raise ValueError("root cluster lies outside the data area")
    if (cluster_count + 2) * 4 > sectors_per_fat * sector_size:
        raise ValueError("FAT is too small for the data area")


validate_layout()

# ext2 follows FAT directly; the kernel mounts it as "/" and FAT on /boot.
EXT2_PARTITION_LBA = PARTITION_LBA + TOTAL_SECTORS
EXT2_SECTORS = 65536
EXT2_PARTITION_TYPE = 0x83
DISK_SECTORS = EXT2_PARTITION_LBA + EXT2_SECTORS
DATA_LBA = RESERVED_SECTORS + FAT_COUNT * SECTORS_PER_FAT
CLUSTER_COUNT = (TOTAL_SECTORS - DATA_LBA) // SECTORS_PER_CLUSTER
KERNEL_MAX_SECTORS = RESERVED_SECTORS - KERNEL_LBA

MAKE_VARS = {
    "FAT32_64_TOTAL_SECTORS": TOTAL_SECTORS,
    "FAT32_64_RESERVED_SECTORS": RESERVED_SECTORS,
    "FAT32_64_FAT_COUNT": FAT_COUNT,
    "FAT32_64_SECTORS_PER_FAT": SECTORS_PER_FAT,
    "FAT32_64_ROOT_CLUSTER": ROOT_CLUSTER,
    "FAT32_64_FSINFO_LBA": FSINFO_LBA,
    "FAT32_64_BACKUP_BOOT_LBA": BACKUP_BOOT_LBA,
    "FAT32_64_BACKUP_FSINFO_LBA": BACKUP_FSINFO_LBA,
    "FAT32_64_VOLUME_ID": VOLUME_ID,
    "FAT32_64_PARTITION_LBA": PARTITION_LBA,
    "STAGE2_64_LBA": STAGE2_LBA,
    "STAGE2_64_SECTORS": STAGE2_SECTORS,
    "KERNEL64_LBA": KERNEL_LBA,
}


SHORT_OK = set(b"$%\'-_@~`!(){}^#&")
LFN_ATTR = 0x0F
LFN_LAST = 0x40
LFN_UNITS_PER_ENTRY = 13
NT_LOWER_BASE = 0x08
NT_LOWER_EXT = 0x10
# Empty FAT mount points, used when FAT is "/" for lack of a usable ext2.
MOUNT_DIRECTORIES = ("tmp", "dev")
# Every ext2 root has these (docs/unix/storage.md); boot, dev and tmp are mounted on.
EXT2_DIRECTORIES = ("bin", "boot", "dev", "etc", "home", "tmp", "usr")


def utf16_name_units(name: str) -> list[int]:
    """Preserve Unicode scalars as UTF-16LE, rejecting unpaired surrogates."""
    try:
        encoded = name.encode("utf-16-le")
    except UnicodeEncodeError as error:
        # POSIX decodes invalid UTF-8 argv bytes using surrogateescape too.
        raise SystemExit("잘못된 UTF-8/Unicode 파일명입니다") from error
    return [int.from_bytes(encoded[i:i + 2], "little")
            for i in range(0, len(encoded), 2)]


def validate_file_name(name: str) -> None:
    """Reject names that the kernel cannot represent or VFAT must alter."""
    units = utf16_name_units(name)
    encoded = name.encode("utf-8")
    if not encoded or len(encoded) >= FD64_NAME_MAX:
        raise SystemExit(f"이름의 UTF-8 길이가 범위를 벗어납니다: {name}")
    if len(units) > FD64_LFN_MAX_UNITS:
        raise SystemExit(f"이름의 UTF-16 길이가 범위를 벗어납니다: {name}")
    if name in (".", "..") or name[-1] in (" ", "."):
        raise SystemExit(f"VFAT에서 허용되지 않는 이름입니다: {name}")
    if any(ord(c) < 0x20 or c in VFAT_FORBIDDEN for c in name):
        raise SystemExit(f"VFAT에서 허용되지 않는 문자가 있습니다: {name}")


def validate_file_size(size: int) -> None:
    if size < 0 or size > FAT_FILE_SIZE_MAX:
        raise SystemExit("파일 크기가 FAT32의 4 GiB 제한을 넘습니다")


def ascii_fold(name: str) -> str:
    return "".join(c.lower() if "A" <= c <= "Z" else c for c in name)


def short_char(c):
    """8.3에 넣을 수 있는 바이트로. 표현할 수 없으면 None (kernel의
    shortname_char와 같은 규칙)."""
    if 0x61 <= c <= 0x7A:
        return c - 32
    if 0x41 <= c <= 0x5A or 0x30 <= c <= 0x39 or c in SHORT_OK:
        return c
    return None


def make_shortname(name):
    """(11바이트 8.3 이름, 원래 이름을 그대로 되살리지 못하면 True)"""
    base, dot, ext = name.rpartition(".")
    if not dot:
        base, ext = name, ""
    lossy = False
    out = []
    for part, limit in ((base, 8), (ext, 3)):
        chars = []
        for c in part.encode("utf-8"):
            m = short_char(c)
            if m is None:
                m = ord("_")
                lossy = True
            if len(chars) < limit:
                chars.append(m)
            else:
                lossy = True
        out.append(bytes(chars).ljust(limit))
    if not out[0].strip():
        out[0] = b"_".ljust(8)
        lossy = True
    return out[0] + out[1], lossy


def case_flags(name):
    base, dot, ext = name.rpartition(".")
    if not dot:
        base, ext = name, ""
    flags = 0
    if not any("A" <= c <= "Z" for c in base):
        flags |= NT_LOWER_BASE
    if not any("A" <= c <= "Z" for c in ext):
        flags |= NT_LOWER_EXT
    return flags


def short_name_text(name11, flags):
    base = name11[:8].rstrip().decode("latin-1")
    ext = name11[8:].rstrip().decode("latin-1")
    if flags & NT_LOWER_BASE:
        base = base.lower()
    if flags & NT_LOWER_EXT:
        ext = ext.lower()
    return f"{base}.{ext}" if ext else base


def short_checksum(name11):
    sum_ = 0
    for c in name11:
        sum_ = (((sum_ & 1) << 7) + (sum_ >> 1) + c) & 0xFF
    return sum_


def lfn_entries(name: str, name11: bytes) -> list[bytes]:
    """긴 이름 엔트리들. 8.3 엔트리 앞에, 역순으로 놓인다."""
    units = utf16_name_units(name)
    total = len(units)
    count = (total + LFN_UNITS_PER_ENTRY - 1) // LFN_UNITS_PER_ENTRY
    if count > FD64_LFN_MAX_UNITS // LFN_UNITS_PER_ENTRY:
        raise SystemExit(f"이름이 너무 깁니다: {name}")
    checksum = short_checksum(name11)
    out = []
    for ord_ in range(count, 0, -1):
        e = bytearray(32)
        e[0] = ord_ | (LFN_LAST if ord_ == count else 0)
        e[11] = LFN_ATTR
        e[13] = checksum
        for i in range(LFN_UNITS_PER_ENTRY):
            index = (ord_ - 1) * LFN_UNITS_PER_ENTRY + i
            if index < total:
                unit = units[index]
            elif index == total:
                unit = 0x0000
            else:
                unit = 0xFFFF
            off = 1 + i * 2 if i < 5 else (14 + (i - 5) * 2 if i < 11 else 28 + (i - 11) * 2)
            struct.pack_into("<H", e, off, unit)
        out.append(bytes(e))
    return out


def name_entries(name, cluster, size):
    """이 파일의 디렉터리 엔트리 전부 (필요하면 긴 이름 + 8.3)."""
    validate_file_name(name)
    validate_file_size(size)
    name11, lossy = make_shortname(name)
    flags = case_flags(name)
    if not lossy and short_name_text(name11, flags) == name:
        return [dir_entry(name11, 0x20, cluster, size, flags)]
    # build 전에 요청 이름과 이 별칭의 유일성을 함께 검사한다.
    base = name11[:8].rstrip()[:6].ljust(6, b" ")
    name11 = (base[:6] + b"~1")[:8] + name11[8:]
    return lfn_entries(name, name11) + [dir_entry(name11, 0x20, cluster, size, 0)]


def dir_entry(name11, attr, cluster, size, nt_flags=0):
    e = bytearray(32)
    e[0:11] = name11
    e[11] = attr
    e[12] = nt_flags
    struct.pack_into("<H", e, 20, (cluster >> 16) & 0xFFFF)
    struct.pack_into("<H", e, 22, FIXED_TIME)
    struct.pack_into("<H", e, 24, FIXED_DATE)
    struct.pack_into("<H", e, 26, cluster & 0xFFFF)
    struct.pack_into("<I", e, 28, size)
    return bytes(e)


def fsinfo_sector():
    s = bytearray(SECTOR_SIZE)
    struct.pack_into("<I", s, 0, 0x41615252)
    struct.pack_into("<I", s, 484, 0x61417272)
    # free count / next free: "unknown", which the spec allows. The kernel
    # never updates FSInfo, so a real count here would go stale on first write.
    struct.pack_into("<I", s, 488, 0xFFFFFFFF)
    struct.pack_into("<I", s, 492, 0xFFFFFFFF)
    struct.pack_into("<I", s, 508, 0xAA550000)
    return bytes(s)


class Volume:
    def __init__(self):
        self.image = bytearray(DISK_SECTORS * SECTOR_SIZE)
        self.fat = [0] * (CLUSTER_COUNT + 2)
        self.fat[0] = 0x0FFFFFF8
        self.fat[1] = FAT32_EOC
        self.next_free = ROOT_CLUSTER

    def alloc_chain(self, count):
        first = self.next_free
        self.next_free += count
        if self.next_free > CLUSTER_COUNT + 2:
            raise SystemExit("image full")
        for i in range(count):
            c = first + i
            self.fat[c] = FAT32_EOC if i == count - 1 else c + 1
        return first

    def write_cluster_data(self, first_cluster, data):
        for i in range(0, len(data), SECTOR_SIZE):
            lba = DATA_LBA + (first_cluster + i // SECTOR_SIZE - 2) * SECTORS_PER_CLUSTER
            chunk = data[i:i + SECTOR_SIZE]
            self.put_sectors(lba, chunk)

    def add_file(self, name, data):
        validate_file_size(len(data))
        clusters = file_cluster_count(len(data))
        first = self.alloc_chain(clusters)
        self.write_cluster_data(first, data)
        return b"".join(name_entries(name, first, len(data)))

    def add_directory(self, name: str) -> bytes:
        """Empty root subdirectory; its ".." names the root as cluster 0."""
        first = self.alloc_chain(1)
        self.write_cluster_data(first, dir_entry(b".          ", 0x10, first, 0) +
                                dir_entry(b"..         ", 0x10, 0, 0))
        name11, _ = make_shortname(name)
        return dir_entry(name11, 0x10, first, 0, case_flags(name))

    def put_sectors(self, lba, data):
        """Write at a partition-relative LBA."""
        offset = (PARTITION_LBA + lba) * SECTOR_SIZE
        self.image[offset:offset + len(data)] = data

    def finish(self, root_first, root_bytes):
        self.write_cluster_data(root_first, root_bytes)
        packed = b"".join(struct.pack("<I", v) for v in self.fat)
        packed = packed.ljust(SECTORS_PER_FAT * SECTOR_SIZE, b"\0")
        for copy in range(FAT_COUNT):
            self.put_sectors(RESERVED_SECTORS + copy * SECTORS_PER_FAT, packed)


def file_cluster_count(size: int) -> int:
    """Keep one allocated cluster for empty files, as in existing images."""
    cluster_bytes = SECTOR_SIZE * SECTORS_PER_CLUSTER
    return max(1, (size + cluster_bytes - 1) // cluster_bytes)


def validate_files(files: list[tuple[str, bytes]]) -> int:
    """Preflight the namespace and all allocations; return root clusters.

    Match the kernel's ASCII-only case folding. Both long names and displayed
    short aliases share the lookup namespace, regardless of input order.
    """
    seen_names = set()
    seen_aliases = set()
    seen_alias_names = set()
    root_bytes = 32  # volume-label entry
    file_clusters = 0
    for name, data in files:
        validate_file_name(name)
        validate_file_size(len(data))
        folded = ascii_fold(name)
        if folded in seen_names:
            raise SystemExit(
                f"중복되거나 대소문자만 다른 이름입니다: {name}"
            )
        entries = name_entries(name, 2, len(data))
        alias = entries[-1][:11]
        alias_name = ascii_fold(short_name_text(alias, entries[-1][12]))
        if (alias in seen_aliases or folded in seen_alias_names or
                alias_name in seen_names):
            raise SystemExit(f"8.3 별칭이 충돌합니다: {name}")
        seen_names.add(folded)
        seen_aliases.add(alias)
        seen_alias_names.add(alias_name)
        root_bytes += 32 * len(entries)
        file_clusters += file_cluster_count(len(data))

    cluster_bytes = SECTOR_SIZE * SECTORS_PER_CLUSTER
    root_clusters = (root_bytes + cluster_bytes - 1) // cluster_bytes
    if root_clusters > CLUSTER_COUNT:
        raise SystemExit("root directory exceeds the volume capacity")
    if root_clusters + file_clusters > CLUSTER_COUNT:
        raise SystemExit("files and root directory exceed the volume capacity")
    return root_clusters


def validate_image(path: Path, expected: bytearray, sectors: int | None = None) -> None:
    """Read back the complete temporary image before publishing it."""
    if sectors is None:
        sectors = DISK_SECTORS
    if (len(expected) != sectors * SECTOR_SIZE or
            path.stat().st_size != len(expected)):
        raise ValueError("temporary image size mismatch")
    chunk_size = 1024 * 1024
    with path.open("rb") as stream:
        for offset in range(0, len(expected), chunk_size):
            if stream.read(chunk_size) != expected[offset:offset + chunk_size]:
                raise ValueError("temporary image content mismatch")
        if stream.read(1):
            raise ValueError("temporary image has extra data")


def publish_image(output: Path, image: bytearray, *, ext2_only: bool = False) -> None:
    """A failed write, close, validation or rename leaves the old file intact."""
    if output.is_symlink():
        raise ValueError("refusing symlink image output")
    mode = stat.S_IMODE(output.stat().st_mode) if output.exists() else None
    temporary = Path(tempfile.mkdtemp(prefix=f".{output.name}.", dir=output.parent))
    try:
        staging = temporary / "image"
        with staging.open("xb") as stream:
            if stream.write(image) != len(image):
                raise OSError(errno.EIO, "short image write")
            stream.flush()
            os.fsync(stream.fileno())
        if ext2_only:
            validate_image(staging, image, EXT2_SECTORS)
        else:
            validate_image(staging, image)
        if mode is not None:
            staging.chmod(mode)
        os.replace(staging, output)
    finally:
        try:
            shutil.rmtree(temporary)
        except OSError as error:
            # Cleanup cannot undo a completed rename or hide the original error.
            print(f"image temporary cleanup failed: {temporary}: {error}", file=sys.stderr)


def mtools_image(image: str | Path) -> str:
    """mtools `-i` argument naming the FAT partition inside a disk image."""
    return f"{image}@@{PARTITION_LBA * SECTOR_SIZE}"


def mbr_sector(code: bytes, *, active: bool = True) -> bytes:
    """MBR code with a FAT32 partition, optionally marked active.

    The kernel takes a FAT boot sector at LBA 0 for a superfloppy, so the MBR
    must not carry a FAT type string where a BPB would.
    """
    if (len(code) != SECTOR_SIZE or code[510:] != b"\x55\xaa" or
            any(code[446:510])):
        raise SystemExit("MBR code must be one sector with an empty partition table")
    if code[54:57] == b"FAT" or code[82:85] == b"FAT":
        raise SystemExit("MBR code looks like a FAT boot sector")
    sector = bytearray(code)
    # CHS fields hold the "use LBA" maximum; the boot code reads by LBA.
    sector[446:478] = (
        struct.pack("<B3sB3sII", 0x80 if active else 0, b"\xfe\xff\xff", MBR_PARTITION_TYPE,
                    b"\xfe\xff\xff", PARTITION_LBA, TOTAL_SECTORS) +
        struct.pack("<B3sB3sII", 0, b"\xfe\xff\xff", EXT2_PARTITION_TYPE,
                    b"\xfe\xff\xff", EXT2_PARTITION_LBA, EXT2_SECTORS))
    return bytes(sector)


def home_owners(root: Path | None) -> list[tuple[str, int, int]]:
    """(directory, uid, gid) of the users' directories under /home in `root`."""
    if root is None or not (root / "etc/passwd").is_file():
        return []
    users = [line.split(":") for line in (root / "etc/passwd").read_text().splitlines()]
    return [(user[5], int(user[2]), int(user[3])) for user in users
            if len(user) == 7 and user[5] == f"/home/{user[0]}" and
            (root / "home" / user[0]).is_dir()]


def ext2_partition(root: Path | None) -> bytes:
    """Format the ext2 partition in the kernel's accepted subset.

    `root`, if given, is copied in by mke2fs -d; debugfs then makes root own
    the copies (-d records this host's owner and last access), but /home/NAME goes to NAME of
    its etc/passwd, and adds the missing EXT2_DIRECTORIES.
    A fixed time and a cleared UUID keep the bytes reproducible. Requires
    e2fsprogs.
    """
    with tempfile.TemporaryDirectory(prefix="mowkow-ext2-") as temporary:
        image = Path(temporary) / "ext2.img"
        with image.open("wb") as stream:
            stream.truncate(EXT2_SECTORS * SECTOR_SIZE)
        command = ["mke2fs", "-q", "-t", "ext2", "-b", "4096", "-I", "128", "-r", "1",
                   "-O", "none,filetype,sparse_super",
                   "-E", "lazy_itable_init=0,root_owner=0:0,"
                   "hash_seed=6d6f776b-6f77-3634-8000-000000000001", "-U", "clear",
                   "-L", "MOWKOW_ROOT", "-F", str(image)]
        if root is not None:
            command[-2:-2] = ["-d", str(root)]
        missing = [name for name in EXT2_DIRECTORIES
                   if root is None or not (root / name).is_dir()]
        script = Path(temporary) / "mkdir.cmd"
        # -d numbers inodes in order from 12, after lost+found.
        copied = {(path.lstat().st_dev, path.lstat().st_ino)
                  for path in root.rglob("*")} if root is not None else ()
        script.write_text("".join(f"sif <{12 + i}> {field}\n" for i in range(len(copied))
                                  for field in ("uid 0", "gid 0", "atime @1767225600")) +
                          "".join(f"mkdir /{name}\n" for name in missing) +
                          "".join(f"sif {home} uid {uid}\nsif {home} gid {gid}\n"
                                  for home, uid, gid in home_owners(root)))
        environment = {**os.environ, "E2FSPROGS_FAKE_TIME": "1767225600"}
        try:
            subprocess.run(command, check=True, capture_output=True, timeout=60, env=environment)
            made = subprocess.run(["debugfs", "-w", "-f", str(script), str(image)],
                                  check=True, capture_output=True, timeout=60, env=environment)
        except FileNotFoundError:
            raise SystemExit("mke2fs and debugfs from e2fsprogs are required to build the image")
        except subprocess.CalledProcessError as error:
            raise SystemExit(f"{error.cmd[0]} failed: " + error.stderr.decode(errors="replace"))
        # debugfs exits 0 even when a command fails; only its banner is expected.
        errors = made.stderr.decode(errors="replace").splitlines()[1:]
        if errors:
            raise SystemExit("debugfs failed: " + "\n".join(errors))
        return image.read_bytes()


def verify_ext2(image: Path, state: str, paths: tuple[str, ...] = ()) -> dict[str, bytes]:
    """Check a built image's ext2 partition after a guest run.

    e2fsck -fn must find nothing to fix, dumpe2fs must report `state` ("clean"
    after a guest shutdown, "not clean" while mounted read-write), and each
    of `paths` is read with debugfs.
    """
    data = Path(image).read_bytes()[EXT2_PARTITION_LBA * SECTOR_SIZE:][:EXT2_SECTORS * SECTOR_SIZE]
    with tempfile.TemporaryDirectory(prefix="mowkow-ext2-") as temporary:
        partition = Path(temporary) / "ext2.img"
        partition.write_bytes(data)
        check = subprocess.run(["e2fsck", "-fn", str(partition)], capture_output=True,
                               text=True, timeout=60)
        if check.returncode != 0:
            raise AssertionError("e2fsck: " + check.stdout + check.stderr)
        header = subprocess.run(["dumpe2fs", "-h", str(partition)], capture_output=True,
                                text=True, check=True, timeout=60).stdout
        if f"Filesystem state:         {state}\n" not in header:
            raise AssertionError(f"ext2 state is not {state!r}:\n{header}")
        return {path: subprocess.run(["debugfs", "-R", "cat " + path, str(partition)],
                                     capture_output=True, check=True, timeout=60).stdout
                for path in paths}


def build(image_path: str | Path, mbr: bytes, boot: bytes, loader: bytes, kernel: bytes,
          h04: bytes, app_specs: list[str], ext2_root: Path | None = None) -> None:
    mbr = mbr_sector(mbr)
    if len(boot) != SECTOR_SIZE:
        raise SystemExit("boot sector must be 512 bytes")
    if len(loader) > STAGE2_SECTORS * SECTOR_SIZE:
        raise SystemExit("loader does not fit in its reserved sectors")
    if len(kernel) > KERNEL_MAX_SECTORS * SECTOR_SIZE:
        raise SystemExit(f"kernel exceeds the reserved region ({KERNEL_MAX_SECTORS} sectors)")

    files = [("H04.FNT", h04)]
    readme = (
        "Mowkow OS x86_64 FAT32 image\r\n"
        "한글 콘솔에서 읽는 UTF-8 파일입니다.\r\n"
    ).encode("utf-8")
    files.append(("README.TXT", readme))
    files.extend(read_specs(app_specs))
    assemble(Path(image_path), mbr, boot, loader, kernel, files, ext2_root=ext2_root)


def read_specs(app_specs: list[str]) -> list[tuple[str, bytes]]:
    files = []
    for spec in app_specs:
        name, sep, path = spec.partition("=")
        if not sep:
            raise SystemExit(f"bad app spec: {spec}")
        with open(path, "rb") as f:
            files.append((name, f.read()))
    return files


def data_bpb() -> bytes:
    """FAT32 BPB for a data volume. No loader follows the BPB."""
    sector = bytearray(SECTOR_SIZE)
    sector[:11] = b"\xeb\x58\x90MOWKOW64"
    struct.pack_into("<HBHBHHBHHHIII", sector, 11, SECTOR_SIZE, SECTORS_PER_CLUSTER,
                     RESERVED_SECTORS, FAT_COUNT, 0, 0, 0xf8, 0, 63, 255,
                     PARTITION_LBA, TOTAL_SECTORS, SECTORS_PER_FAT)
    struct.pack_into("<IHH", sector, 44, ROOT_CLUSTER, FSINFO_LBA, BACKUP_BOOT_LBA)
    struct.pack_into("<BBBI11s8s", sector, 64, 0x80, 0, 0x29, VOLUME_ID,
                     VOLUME_LABEL, b"FAT32   ")
    sector[510:] = b"\x55\xaa"
    return bytes(sector)


def aarch64_root(output: Path, partition: Path, specs: list[str]) -> bytes:
    inputs = [partition, *(Path(spec.partition("=")[2]) for spec in specs)]
    if output.exists() and any(output.samefile(path) for path in inputs):
        raise ValueError("디스크 출력 경로가 입력 파일과 같습니다")
    if partition.stat().st_size != EXT2_SECTORS * SECTOR_SIZE:
        raise ValueError("ext2 파티션 크기가 디스크 배치와 맞지 않습니다")
    root = partition.read_bytes()
    if len(root) != EXT2_SECTORS * SECTOR_SIZE or root[1080:1082] != b"\x53\xef":
        raise ValueError("잘못된 ext2 파티션입니다")
    return root


def build_virt(output: Path, partition: Path, font: Path, specs: list[str]) -> None:
    specs = [f"H04.FNT={font}", *specs]
    root = aarch64_root(output, partition, specs)
    mbr = mbr_sector(bytes(510) + b"\x55\xaa", active=False)
    assemble(output, mbr, data_bpb(), b"", b"", read_specs(specs), ext2=root)


def build_aarch64(output: Path, partition: Path, specs: list[str]) -> None:
    """Reproduce the Pi 5 card layout without touching a live block device."""
    root = aarch64_root(output, partition, specs)
    files = read_specs(specs)
    validate_files(files + [(name, b"") for name in MOUNT_DIRECTORIES])
    layout = (f"label: dos\nlabel-id: 0x50493501\nunit: sectors\n\n"
              f"start={PARTITION_LBA}, size={TOTAL_SECTORS}, "
              f"type={MBR_PARTITION_TYPE:x}, bootable\n"
              f"start={EXT2_PARTITION_LBA}, size={EXT2_SECTORS}, "
              f"type={EXT2_PARTITION_TYPE:x}\n")

    def run(*args: str | Path, data: bytes | None = None) -> bytes:
        return subprocess.run(args, input=data, check=True, stdout=subprocess.PIPE,
                              timeout=30).stdout

    with tempfile.TemporaryDirectory(dir=output.parent) as temporary:
        folder = Path(temporary).resolve()
        disk, fat, boot = folder / "disk", folder / "boot.fat", folder / "files"
        boot.mkdir()
        with disk.open("xb") as stream:
            stream.truncate(DISK_SECTORS * SECTOR_SIZE)
        run("sfdisk", "--no-reread", "--no-tell-kernel", disk, data=layout.encode())
        run("sfdisk", "--verify", disk)
        run("mkfs.fat", "--invariant", "-F", "32", "-R", "32", "-h", str(PARTITION_LBA),
            "-n", "BOOTFS", "-C", fat, str(TOTAL_SECTORS * SECTOR_SIZE // 1024))
        for name, content in files:
            (boot / name).write_bytes(content)
        run("mcopy", "-i", fat, *(boot / name for name, _ in files), "::")
        run("mmd", "-i", fat, *("::" + name for name in MOUNT_DIRECTORIES))
        run("fsck.fat", "-n", fat)
        for name, content in files:
            if run("mtype", "-i", fat, "::" + name) != content:
                raise ValueError(f"부트 파일 검증 실패: {name}")
        if fat.stat().st_size != TOTAL_SECTORS * SECTOR_SIZE:
            raise ValueError("부트 파티션 크기가 디스크 배치와 맞지 않습니다")
        with disk.open("rb") as stream:
            image = bytearray(stream.read(PARTITION_LBA * SECTOR_SIZE))
        image.extend(fat.read_bytes())
        image.extend(root)
    publish_image(output, image)


def assemble(image_path: Path, mbr: bytes, boot: bytes, loader: bytes, kernel: bytes,
             files: list[tuple[str, bytes]], *, ext2_root: Path | None = None,
             ext2: bytes | None = None) -> None:
    # A directory costs what an empty file does (one entry, one cluster), and
    # its name collides like one.
    root_clusters = validate_files(files + [(name, b"") for name in MOUNT_DIRECTORIES])
    if ext2 is None:
        ext2 = ext2_partition(ext2_root)

    # No image allocation or mutation until names and total capacity pass.
    vol = Volume()
    vol.image[:SECTOR_SIZE] = mbr
    vol.image[EXT2_PARTITION_LBA * SECTOR_SIZE:] = ext2
    vol.put_sectors(0, boot)
    vol.put_sectors(BACKUP_BOOT_LBA, boot)
    vol.put_sectors(FSINFO_LBA, fsinfo_sector())
    vol.put_sectors(BACKUP_FSINFO_LBA, fsinfo_sector())
    vol.put_sectors(STAGE2_LBA, loader)
    vol.put_sectors(KERNEL_LBA, kernel)

    # the root directory is itself a cluster chain, so reserve it first and let
    # the files follow; the kernel grows the chain when it runs out of slots
    root_first = vol.alloc_chain(root_clusters)
    if root_first != ROOT_CLUSTER:
        raise SystemExit("root directory must start at cluster 2")

    root = bytearray()
    root += dir_entry(VOLUME_LABEL, 0x08, 0, 0)
    for name, data in files:
        root += vol.add_file(name, data)
    for name in MOUNT_DIRECTORIES:
        root += vol.add_directory(name)
    root = root.ljust(root_clusters * SECTOR_SIZE * SECTORS_PER_CLUSTER, b"\0")
    vol.finish(root_first, root)

    publish_image(Path(image_path), vol.image)


def main() -> int:
    if len(sys.argv) >= 5 and sys.argv[1] == "--aarch64":
        build_aarch64(Path(sys.argv[2]), Path(sys.argv[3]), sys.argv[4:])
        return 0
    if len(sys.argv) >= 5 and sys.argv[1] == "--virt":
        build_virt(Path(sys.argv[2]), Path(sys.argv[3]), Path(sys.argv[4]), sys.argv[5:])
        return 0
    if len(sys.argv) == 4 and sys.argv[1] == "--ext2-only":
        root = Path(sys.argv[2])
        publish_image(Path(sys.argv[3]), bytearray(ext2_partition(root)), ext2_only=True)
        return 0
    if len(sys.argv) >= 2 and sys.argv[1] == "--make-vars":
        for k, v in MAKE_VARS.items():
            print(f"{k}={v}")
        return 0
    root = None
    if len(sys.argv) >= 3 and sys.argv[1] == "--ext2-root":
        root = Path(sys.argv[2])
        del sys.argv[1:3]
    if len(sys.argv) < 7:
        print("usage: mkfat32_64.py [--ext2-root DIR] image mbr.bin boot.bin loader.bin "
              "kernel.bin h04.fnt [NAME=path ...]",
              file=sys.stderr)
        return 2
    blobs = []
    for path in sys.argv[2:7]:
        with open(path, "rb") as f:
            blobs.append(f.read())
    build(sys.argv[1], *blobs, sys.argv[7:], ext2_root=root)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
