"""Check virt guest poweroff and reboot on a private copy of the production disk."""
from __future__ import annotations

import argparse
from pathlib import Path
import shutil
import subprocess
import tempfile

from aarch64_input64 import VirtConsole
from mkfat32_64 import verify_ext2

FILE = "/home/저장"
CONTENT = "한글 자료\n"


def check_disk(disk: Path) -> None:
    files = verify_ext2(disk, "clean", (FILE,))
    if files[FILE] != CONTENT.encode():
        raise AssertionError(f"unexpected ext2 contents after poweroff: {files!r}")


def reboot(qemu: str, image: Path, disk: Path, log: str) -> None:
    with VirtConsole(qemu, image, disk, Path(log + "-write.log")) as console:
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


if __name__ == "__main__":
    main()
