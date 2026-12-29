"""Check diskless virt boot and the parked EL1 PC over PL011 and QMP."""
from __future__ import annotations

import argparse
import json
import re
import shlex
import subprocess
import tempfile
import time
from pathlib import Path


HIGH = 0xffffff8000000000
LOAD = 0x40080000
TIMEOUT = 10
MMU_OK = "virt: RAM and MMIO high, low aliases absent, EL0 denied"


def check_serial(log: str, memory: int) -> None:
    lines = log.splitlines()
    if not lines or not re.fullmatch(
            r"Mowkow OS / QEMU virt / AArch64 EL1 dtb=0x[0-9a-f]{16}", lines[0]):
        raise RuntimeError("missing EL1 banner")
    dtb = int(lines[0].split("=")[1], 16)
    end = 0x40000000 + (memory << 20)
    if dtb % 8 or not 0x40000000 <= dtb < end:
        raise RuntimeError("invalid DTB pointer")
    if lines[1:2] != [f"virt: RAM [0x0000000040000000, {end:#018x})"]:
        raise RuntimeError("unexpected RAM range")
    if memory != 1024:
        if lines[2:] != ["virt: rejected RAM size (require 1 GiB)"]:
            raise RuntimeError("unsupported RAM passed validation")
        return
    if len(lines) != 6 or lines[2] != "virt: DTB OK" or lines[5] != MMU_OK:
        raise RuntimeError("missing device or MMU diagnostics")
    low = re.fullmatch(r"virt: MMU off pc=(0x[0-9a-f]{16})", lines[3])
    high = re.fullmatch(r"virt: MMU on pc=(0x[0-9a-f]{16})", lines[4])
    if not low or not high or not LOAD <= int(low[1], 16) < 0x40800000 or (
            int(high[1], 16) != HIGH + int(low[1], 16)):
        raise RuntimeError("incorrect PC across the MMU switch")


def check_parked(qmp: bytes, image: Path, memory: int) -> None:
    replies = [json.loads(line) for line in qmp.splitlines()]
    registers = next((item.get("return", "") for item in replies if item.get("id") == 1), "")
    match = re.search(r"PC=([0-9a-fA-F]+)", registers)
    if not match or "EL1h" not in registers:
        raise RuntimeError(f"expected EL1h registers, got {replies!r}")
    pc = int(match[1], 16)
    offset = pc - (HIGH if memory == 1024 else 0) - LOAD
    # QEMU advances PC past WFI. Verify the actual opcode in this build.
    if offset < 4 or image.read_bytes()[offset - 4:offset] != b"\x7f\x20\x03\xd5":
        raise RuntimeError(f"unexpected halt PC {pc:#x}")
    print(f"EL1h WFI pc={pc:#018x}")


def boot(qemu: str, image: Path, memory: int, serial: Path) -> None:
    command = [
        qemu, "-accel", "tcg", "-cpu", "cortex-a76", "-smp", "1", "-m", f"{memory}M",
        "-machine", "virt-8.2,gic-version=2,secure=off,virtualization=off",
        "-nodefaults", "-nic", "none", "-display", "none", "-monitor", "none",
        "-serial", f"file:{serial}", "-qmp", "stdio", "-kernel", str(image),
        "-global", "virtio-mmio.force-legacy=false", "-device", "ramfb",
        "-device", "virtio-keyboard-device", "-device", "virtio-mouse-device",
    ]
    print(shlex.join(command), flush=True)
    marker = MMU_OK.encode() if memory == 1024 else b"virt: rejected "
    commands = (
        b'{"execute":"qmp_capabilities"}\n'
        b'{"execute":"human-monitor-command","arguments":{"command-line":"info registers"},'
        b'"id":1}\n{"execute":"quit"}\n'
    )
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as guest:
        try:
            deadline = time.monotonic() + TIMEOUT
            while guest.poll() is None:
                log = serial.read_bytes() if serial.exists() else b""
                if marker in log and log.endswith(b"\n"):
                    break
                if time.monotonic() >= deadline:
                    raise TimeoutError(f"PL011 timeout after {TIMEOUT}s: {log!r}")
                time.sleep(0.02)
            else:
                raise RuntimeError(f"QEMU exited early ({guest.returncode})")
            qmp, _ = guest.communicate(commands, timeout=TIMEOUT)
        finally:
            if guest.poll() is None:
                guest.kill()
    output = serial.read_text(encoding="ascii")
    print(output, end="")
    if guest.returncode:
        raise RuntimeError(f"QEMU exited with {guest.returncode}")
    check_serial(output, memory)
    check_parked(qmp, image, memory)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--image", type=Path, required=True)
    args = parser.parse_args()
    subprocess.run([args.qemu, "--version"], check=True, timeout=TIMEOUT)
    with tempfile.TemporaryDirectory(prefix="mowkow-virt-") as directory:
        for memory in (1024, 128, 512, 2048):
            boot(args.qemu, args.image, memory, Path(directory) / f"{memory}.log")
    print("QEMU virt diskless boot: PASS")


if __name__ == "__main__":
    main()
