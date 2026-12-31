"""작업 디스크로 머꼬 OS AArch64 데스크톱을 실행합니다."""
from __future__ import annotations

import argparse
import json
import os
import shlex
import shutil
import socket
import stat
import subprocess
import tempfile
from pathlib import Path

from aarch64_boot64 import guest_poweroff, virt_command
from aarch64_storage64 import drive


def prepare_disk(source: Path, disk: Path) -> None:
    """Publish only a complete first copy, without replacing another session's disk."""
    disk.parent.mkdir(parents=True, exist_ok=True)
    if not disk.exists():
        with tempfile.TemporaryDirectory(dir=disk.parent) as directory:
            stage = Path(directory) / "guest.img"
            with source.open("rb") as original, stage.open("xb") as copy:
                shutil.copyfileobj(original, copy, 1024 * 1024)
                copy.flush()
                os.fsync(copy.fileno())
            try:
                os.link(stage, disk)
            except FileExistsError:
                pass
    info = disk.lstat()
    if (not stat.S_ISREG(info.st_mode) or disk.samefile(source)
            or info.st_size != source.stat().st_size):
        raise ValueError(f"작업 디스크 경로나 크기를 확인하세요. {disk}")
    with source.open("rb") as original, disk.open("rb") as work:
        if original.read(512) != work.read(512):
            raise ValueError(f"작업 디스크의 파티션 구성이 다릅니다. {disk}")


def desktop(command: list[str]) -> None:
    # Window close and guest poweroff can both exit with status zero.
    # Keep PL011 on stdio and observe shutdown through a private QMP channel.
    monitor, child = socket.socketpair()
    with monitor, child:
        fd = child.fileno()
        command = [*command, "-serial", "stdio", "-chardev", f"socket,id=power,fd={fd}",
                   "-mon", "chardev=power,mode=control"]
        print(shlex.join(command), flush=True)
        with subprocess.Popen(command, pass_fds=(fd,)) as guest:
            child.close()
            try:
                with monitor.makefile("rb") as stream:
                    monitor.settimeout(10)
                    if "QMP" not in json.loads(stream.readline(65536)):
                        raise ValueError("QMP 시작 응답을 확인할 수 없습니다.")
                    monitor.sendall(b'{"execute":"qmp_capabilities"}\n')
                    if json.loads(stream.readline(65536)).get("return") != {}:
                        raise ValueError("QMP 초기화에 실패했습니다.")
                    # User session: wait for the window to close or SYSTEM_OFF.
                    monitor.settimeout(None)
                    powered_off = guest_poweroff(stream)
                status = guest.wait(timeout=10)
            finally:
                if guest.poll() is None:
                    guest.kill()
            if status or not powered_off:
                raise ValueError("정상 종료를 확인하지 못했습니다. 디스크 상태를 확인하세요.")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--disk", type=Path, required=True)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--work-disk", type=Path)
    mode.add_argument("--disposable", action="store_true")
    args = parser.parse_args()
    try:
        subprocess.run([args.qemu, "--version"], check=True, timeout=10)
        with tempfile.TemporaryDirectory(prefix="mowkow-virt-desktop-") as directory:
            disk = args.work_disk or Path(directory) / "guest.img"
            prepare_disk(args.disk, disk)
            print(f"작업 디스크 {disk}")
            print("QEMU 창에서 Shift+Space로 한영을 전환하고 F12로 전체 화면을 전환합니다.")
            if args.disposable:
                print("부팅 검사용 임시 디스크입니다. 종료하면 모든 변경이 사라집니다.")
            print("창을 닫지 말고 root 셸에서 시스템종료 또는 shutdown을 입력하세요.")
            desktop(virt_command(args.qemu, args.image, 1024, drive(disk)))
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        raise SystemExit(f"머꼬 OS 실행 오류. {error}") from error


if __name__ == "__main__":
    main()
