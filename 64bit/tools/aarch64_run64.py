"""임시 디스크로 머꼬 OS AArch64 데스크톱을 실행합니다."""
from __future__ import annotations

import argparse
import shlex
import shutil
import subprocess
import tempfile
from pathlib import Path

from aarch64_boot64 import virt_command
from aarch64_storage64 import drive


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--disk", type=Path, required=True)
    args = parser.parse_args()
    subprocess.run([args.qemu, "--version"], check=True, timeout=10)
    with tempfile.TemporaryDirectory(prefix="mowkow-virt-desktop-") as directory:
        disk = Path(directory) / "guest.img"
        shutil.copyfile(args.disk, disk)
        command = virt_command(args.qemu, args.image, 1024, drive(disk)) + ["-serial", "stdio"]
        print(shlex.join(command))
        print("QEMU 창에서 입력하세요. Shift+Space로 한영을 전환하고 F12로 전체 화면을 전환합니다.")
        print("임시 디스크입니다. 창을 닫으면 저장한 파일을 포함한 모든 변경이 사라집니다.", flush=True)
        raise SystemExit(subprocess.run(command).returncode)


if __name__ == "__main__":
    main()
