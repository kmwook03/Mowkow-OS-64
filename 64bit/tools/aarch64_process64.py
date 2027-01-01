"""Run two UNIX sessions and isolate an intentional child fault in each."""
from __future__ import annotations

import argparse
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from aarch64_input64 import VirtConsole
from mkfat32_64 import mtools_image, verify_ext2


def check_child(text: str, identifier: int) -> None:
    # The deliberate load at zero must be a data abort from EL0. A different
    # fault producing the same wait status is not sufficient evidence.
    registers = r"EL0 FAULT ESR=0x000000009200000[4-7] FAR=0x0000000000000000\n"
    registers += r"ELR=0x000000000040[0-9a-f]{4} SPSR=0x[0-9a-f]{16} SP=0x[0-9a-f]{16}\n"
    registers += "".join(f"X{i}=0x[0-9a-f]{{16}}" + ("\n" if i % 4 == 3 or i == 30 else " ")
                         for i in range(31))
    if not re.fullmatch("session: EXEC\n\n" + registers + f"session {identifier}: PASS\n", text):
        raise AssertionError(f"unexpected child or parent result: {text!r}")


def sessions(console: VirtConsole) -> None:
    before = console.begin("새창")
    console.modes = [console.hangul, True]
    console.wait_seen(before, console.boot_prompt * 2, 20)
    for index in (0, 1):
        console.focus(index)
        start = console.begin(f"/boot/session {index + 1}")
        console.modes[index] = console.hangul
        console.wait_seen(start, f"session {index + 1}: WAIT\n", 20)
    # Resume the first while its peer still owns distinct TLS and FP state.
    for index in (0, 1):
        console.focus(index)
        start = console.begin(str(index + 1))
        check_child(console.ready(start, "child fault and waitpid"), index + 1)
        console.expect("echo $?", "0\n")
        console.modes[index] = console.hangul
    if console.text().count("EL0 FAULT") != 2:
        raise AssertionError("expected exactly two deliberate faults")
    print("Two windows, TLS, FP, fork, exec, SIGSEGV and waitpid: PASS", flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    for name in ("image", "disk", "probe", "log"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    args = parser.parse_args()
    subprocess.run([args.qemu, "--version"], check=True, timeout=10)
    args.log.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="mowkow-virt-process-") as folder:
        disk = Path(folder) / "guest.img"
        shutil.copyfile(args.disk, disk)
        subprocess.run(["mcopy", "-i", mtools_image(disk), str(args.probe), "::session"],
                       check=True, timeout=10)
        with VirtConsole(args.qemu, args.image, disk, args.log) as console:
            sessions(console)
            console.shutdown("shutdown")
        verify_ext2(disk, "clean")


if __name__ == "__main__":
    main()
