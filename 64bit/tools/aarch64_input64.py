"""Drive the production AArch64 desktop through QMP and check PL011 and ext2."""
from __future__ import annotations

import argparse
import shutil
import statistics
import subprocess
import tempfile
import time
from pathlib import Path

from aarch64_boot64 import PROMPT, guest_poweroff, virt_command
from aarch64_login64 import BLACK, BLUE, HEADER
from aarch64_storage64 import CONSOLE, drive
from mkfat32_64 import verify_ext2
from shell_regression64 import ShellConsole
from shutdown_regression64 import ShutdownConsole


class VirtConsole(ShellConsole, ShutdownConsole):
    boot_prompt = PROMPT

    def __init__(self, qemu: str, image: Path, disk: Path, log: Path) -> None:
        command = virt_command(qemu, image, 1024, drive(disk))
        self._start(command, str(log), trace=True)

    def _ready_input(self) -> None:
        # No sacrificial Enter. The first syllable must reach the login shell.
        if not self.text().endswith("\n".join([*CONSOLE, PROMPT])):
            raise AssertionError(self.text())

    def shutdown(self, command: str) -> None:
        super().shutdown(command)
        # The final Enter was submitted without waiting for a reply. The
        # owned process has exited, so the remaining socket data is finite.
        self.connection.settimeout(2)
        with self.connection.makefile("rb") as stream:
            data = self.received + stream.read(65536)
        if not guest_poweroff(data.splitlines()):
            raise AssertionError(f"expected guest poweroff, got {data!r}")
        print(f"PSCI guest shutdown ({command}): PASS", flush=True)

    def keys(self) -> None:
        self.expect("위치", "/home\n")
        before = len(self.text())
        self.type("출력 학")
        self.press("backspace")
        self.type("ㄴ글")
        self.press("ret")
        if self.ready(before, "preedit deletion") != "출력 한글\n한글\n":
            raise AssertionError(self.text()[before:])
        self.begin("cat")
        if self.ready(self.press("ctrl-c", 1), "interrupt cat") != "^C\n":
            raise AssertionError("missing Ctrl-C echo")
        self.expect("echo $?", "130\n")
        print("First key, Hangul composition, deletion and Ctrl-C: PASS", flush=True)

    def interpreters(self) -> None:
        self.expect("출력 21 | python -c 'print(int(input())*2)' > 답", "")
        self.expect("읽기 < 답", "42\n")
        self.expect("머꼬 /boot/hello.mk | 읽기 > 인사", "")
        self.expect("읽기 인사", "(안녕, 머꼬?)\n")
        print("Pipes, redirection, MicroPython and Mowkow: PASS", flush=True)

    def disk_reads(self) -> int:
        device, = self._qmp({"execute": "query-blockstats"})["return"]
        return device["stats"]["rd_operations"]

    def timed_listing(self, command: str) -> tuple[str, float]:
        before = len(self.text())
        self.type(command)
        # Exclude typing and the harness's normal post-key delay.
        start = time.monotonic()
        self._send_event(["ret"])
        reply = self.ready(before, command, interval=0.001)
        elapsed = (time.monotonic() - start) * 1000
        echo, newline, output = reply.partition("\n")
        if not newline or echo != command:
            raise AssertionError(f"{command}: unexpected echo {reply!r}")
        return output, elapsed

    def listings(self) -> None:
        # The small shell may install separate copies of the two tools.
        # Warm both before checking device traffic, independent of TCG speed.
        output, first = self.timed_listing("ls /bin")
        names = output.split()
        if not {"ls", "목록", "init", "login", "sh"}.issubset(names):
            raise AssertionError(f"incomplete /bin listing: {output!r}")
        korean, _ = self.timed_listing("목록 /bin")
        if korean != output:
            raise AssertionError(f"목록 /bin: {korean!r}, want {output!r}")
        before = self.disk_reads()
        samples = []
        for _ in range(5):
            listing, elapsed = self.timed_listing("ls /bin")
            if listing != output:
                raise AssertionError(f"ls /bin: {listing!r}, want {output!r}")
            samples.append(elapsed)
        reads = self.disk_reads() - before
        if reads:
            raise AssertionError(f"warm ls /bin issued {reads} disk reads")
        print(f"ls /bin Enter to prompt: first {first:.1f} ms, "
              f"warm median ({len(samples)}) {statistics.median(samples):.1f} ms", flush=True)
        print("ls and 목록 agree, warm /bin listing without disk reads: PASS", flush=True)

    def window(self, path: Path, fullscreen: bool) -> None:
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            self._qmp({"execute": "screendump", "arguments": {"filename": str(path)}})
            ppm = path.read_bytes()
            if not ppm.startswith(HEADER) or len(ppm) != len(HEADER) + 1024 * 768 * 3:
                raise AssertionError("bad ramfb capture")
            title = len(HEADER) + (110 * 1024 + 100) * 3
            footer = len(HEADER) + (760 * 1024 + 500) * 3
            colors = ppm[title:title + 3], ppm[footer:footer + 3]
            if colors == ((BLACK, BLACK) if fullscreen else (BLUE, b"\xc6" * 3)):
                return
            time.sleep(0.05)
        raise AssertionError(f"fullscreen={fullscreen}, unexpected title/footer: {colors!r}")

    def desktop(self, directory: Path) -> None:
        self.press("f12")
        self.window(directory / "fullscreen.ppm", True)
        self.press("f12")
        self.window(directory / "window.ppm", False)
        before = self.begin("새창")
        self.modes = [self.hangul, True]
        self.wait_seen(before, PROMPT * 2, 20)
        self.hangul = True
        self.expect("이동 /tmp", "", "/tmp")
        self.modes[1] = self.hangul
        # Both shells share PL011. Distinct working directories prove that
        # clicking each taskbar entry really moved keyboard focus.
        for index, cwd in ((0, "/home"), (1, "/tmp"), (0, "/home")):
            self.focus(index)
            self.cwd = "~" if index == 0 else cwd
            self.expect("위치", cwd + "\n")
            self.modes[index] = self.hangul
        print("F12 ramfb transitions and mouse focus between shells: PASS", flush=True)

    def editor(self) -> None:
        before = self.begin("나노 새글")
        self.wait_seen(before, "새 파일", 15)
        self.wait_seen(before, "^X 종료", 15)
        self.type("한글")
        self.press("left")
        self.type("가")
        self.press("right")
        self.type("끝")
        self.wait_seen(self.press("ctrl-s"), "1줄 저장됨", 15)
        self.ready(self.press("ctrl-x"), "nano exit")
        self.expect("읽기 새글", "한가글끝\n")
        print("nano arrows, save and shell readback: PASS", flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qemu", default="qemu-system-aarch64")
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--disk", type=Path, required=True)
    parser.add_argument("--log", type=Path, required=True)
    parser.add_argument("--no-nano", action="store_true")
    args = parser.parse_args()
    subprocess.run([args.qemu, "--version"], check=True, timeout=10)
    args.log.parent.mkdir(parents=True, exist_ok=True)
    print(f"PL011: {args.log}", flush=True)
    with tempfile.TemporaryDirectory(prefix="mowkow-virt-input-") as temporary:
        directory = Path(temporary)
        disk = directory / "guest.img"
        shutil.copyfile(args.disk, disk)
        with VirtConsole(args.qemu, args.image, disk, args.log) as console:
            console.keys()
            console.listings()
            console.interpreters()
            console.desktop(directory)
            if not args.no_nano:
                console.editor()
            for marker in ("EXCEPTION", "EL0 FAULT", "EL1 PANIC", "virtio-input",
                           "key dropped", "virt: panic"):
                if marker in console.text():
                    raise AssertionError(f"{marker} on PL011")
            console.shutdown("시스템종료")
        expected = {"/home/답": b"42\n", "/home/인사": "(안녕, 머꼬?)\n".encode()}
        if not args.no_nano:
            expected["/home/새글"] = "한가글끝\n".encode()
        files = verify_ext2(disk, "clean", tuple(expected))
        if files != expected:
            raise AssertionError(f"unexpected ext2 bytes: {files!r}")
        print("Host ext2 readback: PASS")


if __name__ == "__main__":
    main()
