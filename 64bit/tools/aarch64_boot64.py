"""Check virt boot and preemption over PL011 and QMP."""
from __future__ import annotations

import argparse
import json
import re
import shlex
import subprocess
import tempfile
import time
from collections.abc import Iterable
from pathlib import Path


HIGH = 0xffffff8000000000
LOAD = 0x40080000
TIMEOUT = 10
PROMPT = "~ $ "
LOGIN_FAILED = "로그인 시작 실패. 키를 눌러 다시 시도하세요."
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
    if len(lines) < 6 or lines[2] != "virt: DTB OK" or lines[5] != MMU_OK:
        raise RuntimeError("missing device or MMU diagnostics")
    low = re.fullmatch(r"virt: MMU off pc=(0x[0-9a-f]{16})", lines[3])
    high = re.fullmatch(r"virt: MMU on pc=(0x[0-9a-f]{16})", lines[4])
    if not low or not high or not LOAD <= int(low[1], 16) < 0x40800000 or (
            int(high[1], 16) != HIGH + int(low[1], 16)):
        raise RuntimeError("incorrect PC across the MMU switch")
    check_scheduler(lines[6:12])


def check_scheduler(lines: list[str]) -> None:
    if len(lines) != 6 or lines[0] != "M3: exceptions + scheduler + high-half paging OK":
        raise RuntimeError("missing scheduler diagnostics")
    if lines[1] != "virt: pool [0x0000000040800000, 0x0000000060000000)":
        raise RuntimeError("incorrect allocator pool")
    number = r"(0x[0-9a-f]{8})"
    timer = re.fullmatch(f"CNTP: PPI={number} CNTFRQ={number} TVAL={number}", lines[2])
    if not timer:
        raise RuntimeError("missing timer configuration")
    irq, frequency, interval = (int(field, 16) for field in timer.groups())
    if irq != 30 or interval == 0 or interval != frequency // 100:
        raise RuntimeError("expected PPI 30 and 100 Hz")
    progress = []
    for line in lines[3:5]:
        pattern = f"scheduler: ticks={number} switches={number} main={number} worker={number}"
        sample = re.fullmatch(pattern, line)
        if not sample:
            raise RuntimeError("missing scheduler sample")
        progress.append([int(field, 16) for field in sample.groups()])
    first, last = progress
    if min(first) < 1 or first[0] < 50 or last[0] - first[0] < 50 or any(
            after <= before for before, after in zip(first, last)):
        raise RuntimeError("insufficient IRQ or task progress")
    fp = re.fullmatch(f"FP/SIMD: a={number} b={number} PASS", lines[5])
    if not fp or min(int(field, 16) for field in fp.groups()) < 16:
        raise RuntimeError("FP/SIMD context test did not complete")


def check_cpu(qmp: bytes, image: Path, memory: int, shell: bool) -> None:
    replies = [json.loads(line) for line in qmp.splitlines()]
    registers = next((item.get("return", "") for item in replies if item.get("id") == 1), "")
    match = re.search(r"PC=([0-9a-fA-F]+)", registers)
    # A live shell can return from write before QMP samples the CPU.
    if shell and match and "EL0t" in registers and 0x400000 <= int(match[1], 16) < 0x800000:
        print(f"EL0t user pc={int(match[1], 16):#018x}")
        return
    if not match or "EL1h" not in registers:
        raise RuntimeError(f"expected EL1h registers, got {replies!r}")
    pc = int(match[1], 16)
    if memory == 1024:
        # IRQs stay enabled. QMP can sample a task or the exception handler.
        if not HIGH + LOAD <= pc < HIGH + LOAD + image.stat().st_size:
            raise RuntimeError(f"expected high kernel PC, got {pc:#x}")
        print(f"EL1h high pc={pc:#018x}")
        return
    offset = pc - LOAD
    # QEMU advances PC past WFI. Verify the actual opcode in this build.
    if offset < 4 or image.read_bytes()[offset - 4:offset] != b"\x7f\x20\x03\xd5":
        raise RuntimeError(f"unexpected halt PC {pc:#x}")
    print(f"EL1h WFI pc={pc:#018x}")


def guest_poweroff(lines: Iterable[bytes]) -> bool:
    """Require exactly one guest shutdown. Reject quit, host signals and EOF alone."""
    found = False
    for item in map(json.loads, lines):
        if item.get("event") == "SHUTDOWN":
            data = item.get("data", {})
            if found or data.get("guest") is not True or data.get("reason") != "guest-shutdown":
                return False
            found = True
    return found


def virt_command(qemu: str, image: Path, memory: int, drive: tuple[str, ...]) -> list[str]:
    """Use the same machine, firmware interface and input devices for every display."""
    return [
        qemu, "-accel", "tcg", "-cpu", "cortex-a76", "-smp", "1", "-m", f"{memory}M",
        "-machine", "virt-8.2,gic-version=2,secure=off,virtualization=off",
        "-nodefaults", "-nic", "none", "-monitor", "none",
        "-kernel", str(image),
        "-global", "virtio-mmio.force-legacy=false", *drive, "-device", "ramfb",
        "-device", "virtio-keyboard-device", "-device", "virtio-mouse-device",
    ]


def boot(qemu: str, image: Path, memory: int, serial: Path,
         drive: tuple[str, ...] = (), *, screen: Path | None = None) -> list[str]:
    command = virt_command(qemu, image, memory, drive)
    command.extend(["-display", "none", "-serial", f"file:{serial}", "-qmp", "stdio"])
    print(shlex.join(command), flush=True)
    markers = (b"virt: rejected ", b"virt: panic ", LOGIN_FAILED.encode())
    commands = [{"execute": "qmp_capabilities"},
                {"execute": "human-monitor-command", "id": 1,
                 "arguments": {"command-line": "info registers"}}]
    if screen:
        commands.append({"execute": "screendump", "id": 2,
                         "arguments": {"filename": str(screen)}})
    commands.append({"execute": "quit"})
    requests = b"".join(json.dumps(command).encode() + b"\n" for command in commands)
    # QEMU opens its chardev after Popen returns. Never match the prompt
    # from a previous boot while waiting for that truncation.
    serial.write_bytes(b"")
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as guest:
        try:
            deadline = time.monotonic() + TIMEOUT
            while guest.poll() is None:
                log = serial.read_bytes()
                if log.endswith(PROMPT.encode()) or (
                        log.endswith(b"\n") and any(marker in log for marker in markers)):
                    break
                if time.monotonic() >= deadline:
                    raise TimeoutError(f"PL011 timeout after {TIMEOUT}s")
                time.sleep(0.02)
            else:
                raise RuntimeError(f"QEMU exited early ({guest.returncode})")
            if screen:
                # Observe the idle terminal for a second. This also lets the
                # compositor finish tiles queued after the last serial byte.
                time.sleep(1)
                if guest.poll() is not None or serial.read_bytes() != log:
                    raise RuntimeError(f"unstable login: {serial.read_bytes()!r}")
            qmp, _ = guest.communicate(requests, timeout=TIMEOUT)
        finally:
            if guest.poll() is None:
                guest.kill()
                guest.wait(timeout=TIMEOUT)
            # These logs live in temporary directories. Preserve the last
            # complete exception frame even on timeout or early guest exit.
            print(serial.read_text(encoding="utf-8", errors="replace").rstrip(), flush=True)
    output = serial.read_text(encoding="utf-8")
    if guest.returncode:
        raise RuntimeError(f"QEMU exited with {guest.returncode}")
    if screen and {"id": 2, "return": {}} not in map(json.loads, qmp.splitlines()):
        raise RuntimeError(f"QMP screendump failed: {qmp!r}")
    check_serial(output, memory)
    check_cpu(qmp, image, memory, output.endswith(PROMPT))
    storage = output.splitlines()[12:]
    if memory == 1024 and not drive and storage != ["virt: rejected virtio-blk unavailable"]:
        raise RuntimeError("diskless boot must reject missing storage")
    return storage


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
