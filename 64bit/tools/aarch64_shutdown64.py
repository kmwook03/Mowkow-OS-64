"""Check virt guest poweroff and reboot on a private copy of the production disk."""
from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

from aarch64_input64 import VirtConsole
from ext2_regression64 import BLOCK, SHUTDOWN_REFUSED, FaultConsole, debugfs
from mkfat32_64 import EXT2_PARTITION_LBA, EXT2_SECTORS, SECTOR_SIZE, verify_ext2

FILE = "/home/저장"
CONTENT = "한글 자료\n"


def check_disk(disk: Path) -> None:
    files = verify_ext2(disk, "clean", (FILE,))
    if files[FILE] != CONTENT.encode():
        raise AssertionError(f"unexpected ext2 contents after poweroff: {files!r}")


def reboot(qemu: str, image: Path, disk: Path, log: str) -> None:
    with VirtConsole(qemu, image, disk, Path(log + "-create.log")) as console:
        console.expect("사용자전환 user", "")
        console.expect("시스템종료 ; 출력 $?", "시스템종료: 실행 실패: 허용되지 않습니다\n1\n")
        console.expect("종료", "")
        print("Unprivileged shutdown refused: PASS", flush=True)
        console.expect("출력 한글 자료 > 저장", "")
        console.expect("읽기 저장", CONTENT)
        console.expect("세기 < 저장", "1 2 14\n")
        console.shutdown("shutdown")
    check_disk(disk)
    with VirtConsole(qemu, image, disk, Path(log + "-reboot.log")) as console:
        console.expect("읽기 저장", CONTENT)
        console.expect("세기 < 저장", "1 2 14\n")
        # A clean reboot must still accept writes.
        console.expect("출력 확인 > 재부팅", "")
        console.expect("읽기 재부팅", "확인\n")
        console.shutdown("시스템종료")
    check_disk(disk)
    print("Reboot, Korean path, 14 bytes and clean ext2 after both boots: PASS", flush=True)


class FaultGuest(VirtConsole, FaultConsole):
    def fault(self, operation: str, command: str, sector: int | None = None) -> str:
        self.inject(operation, sector)
        start = len(self.text())
        self.begin(command)
        output = self.ready(start, operation)
        if output.count(f"[poll] virtio-blk {operation} request status@") != 1:
            raise AssertionError(f"missing or repeated {operation} fault: {output!r}")
        if "입출력 오류" not in output:
            raise AssertionError(f"missing guest EIO after {operation}: {output!r}")
        if operation != "flush":
            self.heal()
        return output

    def protected(self) -> None:
        output = self.ready(self.begin("출력 금지 > 실패"), "write after error")
        if "입출력 오류" not in output:
            raise AssertionError(f"expected EIO after volume failure: {output!r}")
        self.expect("읽기 저장", CONTENT)
        output = self.ready(self.begin("시스템종료"), "poweroff after error")
        if output.count(SHUTDOWN_REFUSED) != 1 or "저장 완료" in output:
            raise AssertionError(f"expected shutdown refusal: {output!r}")
        self.expect("읽기 저장", CONTENT)


def faults(qemu: str, image: Path, seed: Path, log: str) -> None:
    # Work from the verified clean copy. Target only the data block so the
    # shell and helpers still load and ext2 can record the error flag.
    block = int(debugfs(seed, f"bmap {FILE} 0").strip())
    if not 0 < block < EXT2_SECTORS * SECTOR_SIZE // BLOCK:
        raise AssertionError(f"invalid data block: {block}")
    sector = EXT2_PARTITION_LBA + block * (BLOCK // SECTOR_SIZE)
    for operation in ("read", "write", "flush"):
        disk = seed.with_name(operation + ".img")
        shutil.copyfile(seed, disk)
        with FaultGuest(qemu, image, disk, Path(log + "-" + operation + ".log")) as console:
            if operation == "read":
                output = console.fault("read", "읽기 저장", sector)
                if CONTENT in output:
                    raise AssertionError(f"unexpected failed read: {output!r}")
                console.expect("읽기 저장", CONTENT)
                console.expect("출력 복구 > 확인", "")
                console.expect("읽기 확인", "복구\n")
                console.shutdown("shutdown")
            else:
                if operation == "write":
                    console.fault("write", "출력 추가 >> 저장", sector)
                else:
                    output = console.fault("flush", "shutdown")
                    if SHUTDOWN_REFUSED not in output:
                        raise AssertionError(f"flush did not stop shutdown: {output!r}")
                # End the disposable session only after observing a live shell.
                console.protected()
        state = "clean" if operation == "read" else "not clean with errors"
        if verify_ext2(disk, state, (FILE,))[FILE] != CONTENT.encode():
            raise AssertionError(f"{operation} fault changed the test file")
        print(f"VirtIO {operation} fault, ext2 {state}: PASS", flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--disk", type=Path, required=True)
    parser.add_argument("--log", type=Path, required=True)
    args = parser.parse_args()
    subprocess.run([args.qemu, "--version"], check=True, timeout=10)
    args.log.parent.mkdir(parents=True, exist_ok=True)
    print(f"PL011 log prefix: {args.log}", flush=True)
    with tempfile.TemporaryDirectory(prefix="mowkow-virt-shutdown-") as temporary:
        disk = Path(temporary) / "guest.img"
        shutil.copyfile(args.disk, disk)
        reboot(args.qemu, args.image, disk, str(args.log))
        faults(args.qemu, args.image, disk, str(args.log))


if __name__ == "__main__":
    main()
