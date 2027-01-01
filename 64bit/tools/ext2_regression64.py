#!/usr/bin/env python3
"""ext2 on a disposable image: guest readback across reboots, and device faults.

Each boot runs tests/unix_ext2_probe64.c modes. Faults come from QEMU's
blkdebug filter, put under the running guest's disk and, for reads and writes,
taken out again, so the same boot also shows whether the driver recovers. After
every boot the host checks the partition with e2fsck and debugfs.
"""
from __future__ import annotations

import argparse
import re
import shutil
import subprocess
import tempfile
from pathlib import Path

import mkfat32_64 as layout
from shutdown_regression64 import ShutdownConsole

ROOT = Path(__file__).resolve().parents[2]
BLOCK = 4096
DENSE, FAR = 40, 1500
EXT2_START = layout.EXT2_PARTITION_LBA * layout.SECTOR_SIZE
EXT2_END = EXT2_START + layout.EXT2_SECTORS * layout.SECTOR_SIZE
SHUTDOWN_REFUSED = "저장장치 동기화에 실패해 시스템 종료를 취소했습니다."


def pattern(index: int) -> bytes:
    return bytes((index * 7 + i + i // 256) & 255 for i in range(BLOCK))


BIG = (b"".join(map(pattern, range(DENSE))) + bytes((FAR - DENSE) * BLOCK) + pattern(FAR))
FILES = {
    "/keep/big": BIG,
    '"/keep/한글 이름.txt"': "내용\n".encode(),
    "/keep/link": "내용\n".encode(),
    "/keep/moved/in": b"in\n",
    "/keep/cut": pattern(FAR)[:100] + bytes(5900),
    "/keep/seed": b"new seed\n",
    "/keep/mapped": pattern(FAR)[:9] + bytes(2 * BLOCK - 9) + pattern(DENSE)[:BLOCK - 10],
}


class FaultConsole(ShutdownConsole):
    def probe(self, mode: str) -> None:
        output = self.run(f"iolaunch {mode}")
        if f"ext2: PASS {mode}\n" not in output or "종료 코드: 0\n" not in output:
            raise AssertionError(f"probe {mode}: {output!r}; see {self.log_path}")

    def inject(self, iotype: str, sector: int | None = None) -> None:
        """Fail every request of a type, or those that touch one disk sector."""
        rule = {"event": "none", "iotype": iotype, "errno": 5, "once": False}
        if sector is not None:
            rule["sector"] = sector
        self._qmp({"execute": "blockdev-add", "arguments": {
            "driver": "blkdebug", "node-name": "faults", "image": "media",
            "inject-error": [rule]}})
        self.route("faults")

    def heal(self) -> None:
        """Not for flush faults: QEMU itself flushes the node it removes."""
        self.route("media")
        self._qmp({"execute": "blockdev-del", "arguments": {"node-name": "faults"}})

    def route(self, node: str) -> None:
        self._qmp({"execute": "blockdev-reopen", "arguments": {"options": [
            {"driver": "raw", "node-name": "disk", "file": node}]}})


def build_image(folder: Path, probe: str = "unix_ext2_probe64.c",
                shell_files: dict[str, bytes] | None = None) -> Path:
    """With `shell_files`, also the system's own programs and those files."""
    programs = []
    for architecture, compiler, flags in (
            ("aarch64", "aarch64-none-elf-gcc",
             ("-mgeneral-regs-only", "-mno-outline-atomics")),
            ("x86_64", "x86_64-elf-gcc", ("-mno-red-zone",))):
        sysroot = ROOT / "build64/unix64" / architecture / "sysroot"
        for name, script, extra in (
                ("iolaunch", "64bit/app64/app64.ld", ["-DEXEC_LAUNCHER64"]),
                ("ioprobe", "64bit/unix64/unix64.ld", [])):
            output = folder / f"{architecture}-{name}.elf"
            subprocess.run(
                [compiler, "-O2", "-ffreestanding", "-fno-stack-protector", "-fno-pic",
                 "-fno-pie", "-fno-asynchronous-unwind-tables", "-nostdlib", "-static",
                 "-Wall", "-Wextra", "-Werror", *flags, *extra,
                 "-I", str(sysroot / "usr/include"), "-Wl,-z,noexecstack",
                 f"-Wl,-T,{ROOT / script}", "-o", str(output),
                 str(ROOT / "64bit/tests/unix_exec_entry64.S"),
                 str(ROOT / "64bit/tests" / probe),
                 str(sysroot / "usr/lib/syscall64.o")], check=True, timeout=30)
            if architecture == "x86_64":
                programs.append(f"{name}={output}")
    tree = folder / "tree"
    tree.mkdir()
    (tree / "seed").write_bytes(b"old seed, replaced by rename\n")
    if shell_files is not None:
        shutil.copytree(ROOT / "build64/rootfs", tree, dirs_exist_ok=True)
        programs.append(f"sh={ROOT / 'build64/app/sh/sh.elf'}")
        for name, data in shell_files.items():
            (tree / name).parent.mkdir(exist_ok=True)
            (tree / name).write_bytes(data)
    image = folder / "disk.img"
    boot = [(ROOT / "build64" / name).read_bytes() for name in (
        "boot/mbr64.bin", "boot/boot64.bin", "boot/loader64.bin", "kernel/kernel64-test.bin")]
    layout.build(image, boot[0], boot[1], boot[2], boot[3],
                 (ROOT / "common/font/H04.FNT").read_bytes(), programs, ext2_root=tree)
    return image


def debugfs(image: Path, request: str) -> str:
    return subprocess.run(["debugfs", "-R", request, f"{image}?offset={EXT2_START}"],
                          capture_output=True, text=True, check=True, timeout=60).stdout


def check_disk(image: Path, state: str) -> None:
    """Contents and metadata as the host's ext2 tools see them."""
    found = layout.verify_ext2(image, state, tuple(FILES))
    wrong = [path for path, data in FILES.items() if found[path] != data]
    if wrong:
        raise AssertionError(f"host readback differs: {wrong}")
    for path, mode, links in (("/keep", "0755", 3), ("/keep/moved", "0755", 2),
                              ("/keep/link", "0644", 2), ("/keep/big", "0644", 1),
                              ("/keep/cut", "01751", 1)):
        text = debugfs(image, f"stat {path}")
        if f"Mode:  {mode}" not in text or f"Links: {links} " not in text:
            raise AssertionError(f"metadata of {path}: {text}")
    if "User: 70001   Group: 80000 " not in text:
        raise AssertionError(f"owner of {path}: {text}")


def repair(image: Path) -> None:
    """What storage.md asks of the user after a failure, on this copy."""
    data = bytearray(image.read_bytes())
    with tempfile.TemporaryDirectory(prefix="mowkow-ext2-") as temporary:
        partition = Path(temporary) / "ext2.img"
        partition.write_bytes(data[EXT2_START:EXT2_END])
        # 1: errors corrected.
        status = subprocess.run(["e2fsck", "-fy", str(partition)], capture_output=True,
                                timeout=60).returncode
        if status not in (0, 1):
            raise AssertionError(f"e2fsck -fy: {status}")
        data[EXT2_START:EXT2_END] = partition.read_bytes()
    image.write_bytes(data)


def run(ahci: bool, log: str) -> None:
    with tempfile.TemporaryDirectory(prefix="ext2-regression64-") as temporary:
        image = build_image(Path(temporary))
        with FaultConsole(str(image), ahci, log + "-create.log") as console:
            console.probe("create")
            console.shutdown("shutdown")
        check_disk(image, "clean")
        block = int(re.findall(r"\d+", debugfs(image, "bmap /keep/big 0"))[-1])
        sector = layout.EXT2_PARTITION_LBA + block * (BLOCK // layout.SECTOR_SIZE)
        with FaultConsole(str(image), ahci, log + "-write.log") as console:
            console.probe("verify")
            print("contents and metadata after a reboot: PASS", flush=True)
            console.inject("read", sector)
            console.probe("read")
            console.heal()
            console.probe("verify")
            console.inject("write", sector)
            console.probe("write")
            console.heal()
            console.probe("stopped")
            if SHUTDOWN_REFUSED not in console.run("shutdown"):
                raise AssertionError(f"shutdown ignored a failed write: {console.log_path}")
            console.probe("stopped")
        check_disk(image, "not clean with errors")
        print("read fault recovered, write fault stops writes: PASS", flush=True)
        with FaultConsole(str(image), ahci, log + "-readonly.log") as console:
            console.probe("only")
            console.shutdown("shutdown")
        check_disk(image, "not clean with errors")
        repair(image)
        with FaultConsole(str(image), ahci, log + "-flush.log") as console:
            console.probe("verify")
            console.inject("flush")
            console.probe("flush")
            if SHUTDOWN_REFUSED not in console.run("shutdown"):
                raise AssertionError(f"shutdown ignored a failed flush: {console.log_path}")
            # Still running, still readable; then the power goes.
            console.probe("stopped")
        check_disk(image, "not clean with errors")
        print("read-only until e2fsck, flush fault refuses shutdown: PASS", flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ahci", action="store_true")
    parser.add_argument("--log", default="/tmp/mowkow-ext2-64", help="serial log prefix")
    args = parser.parse_args()
    run(args.ahci, args.log)


if __name__ == "__main__":
    main()
