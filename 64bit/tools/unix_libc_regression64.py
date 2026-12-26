#!/usr/bin/env python3
"""Execute real static mlibc probes on a disposable x86 Mowkow image."""
from __future__ import annotations

import argparse
from pathlib import Path
import re
import subprocess
import shutil
import tempfile
import time

import mkfat32_64
from process_regression64 import ProcessConsole
from socket_regression64 import Peer

ROOT = Path(__file__).resolve().parents[2]


class LibcConsole(ProcessConsole):
    def _check_alive(self) -> None:
        super()._check_alive()
        if any(marker in self.text() for marker in
               ("libc: FAIL", "__ensure(", "종료 코드: 127")):
            raise AssertionError(f"libc probe failed; see {self.log_path}")

# Most lines are bad; "tail" is what follows the first 511 bytes of a long one.
PASSWD = ("root:x:0:0:root:/home:/bin/sh\nshort:x:5\n:x:5:0::/:/bin/sh\n\n"
          "blank:x::0::/:/bin/sh\nwrapped:x:4294967296:0::/:/bin/sh\n"
          "minus:x:-1:0::/:/bin/sh\nmany:x:5:5:a:b:c:d\n" +
          "#" * 511 + "tail:x:0:0::/:/bin/sh\n" +
          "long:x:1003:1003:" + "g" * 3000 + ":/:/bin/sh\n"
          "highest:x:4294967294:4294967294::/:\n"
          "last:x:1004:1004:The Last:/home/last:/bin/zsh")
GROUP = ("root:x:0:\nbare:x:9\nteam:x:2000:last,,other,\n" +
         "".join(f"g{gid}:x:{gid}:many\n" for gid in range(100, 116)) + "end:x:3000:last")
HOSTS = ("# comment\n127.0.0.1\tlocalhost # and more\n1.2.3 second\n10.9.8.7\n" +
         "9.9.9.9 " + "x" * 600 + " second\n10.9.8.7   first second\tthird")


def build_probe(folder: Path, architecture: str,
                sysroot: Path) -> tuple[Path, Path, Path, Path]:
    prefix = "x86_64-elf" if architecture == "x86_64" else "aarch64-none-elf"
    lib = sysroot / "usr/lib"
    compiler = prefix + "-gcc"
    compiler_objects = {name: subprocess.check_output(
        [compiler, f"-print-file-name={name}.o"], text=True).strip()
        for name in ("crtbegin", "crtend")}
    probe, launcher = folder / f"{architecture}-libc.elf", folder / f"{architecture}-launch.elf"
    threads = folder / f"{architecture}-pthread.elf"
    net = folder / f"{architecture}-net.elf"
    compiler_include = subprocess.check_output(
        [compiler, "-print-file-name=include"], text=True).strip()
    common = [compiler, "-D__mowkow__", "-D_GNU_SOURCE", "-std=c11", "-O2",
              "-fno-stack-protector",
              "-ffreestanding", "-fno-pie", "-no-pie", "-nostdinc", "-nostdlib", "-static",
              "-isystem", str(sysroot / "usr/include"), "-isystem", compiler_include,
              "-Wl,-z,noexecstack",
              "-Wall", "-Wextra", "-Werror"]
    common += ["-mno-red-zone"] if architecture == "x86_64" else ["-mno-outline-atomics"]
    for output, sources in ((probe, ("unix_libc_probe64.c", "unix_signal_return64.S")),
                            (threads, ("unix_pthread_probe64.c",)),
                            (net, ("unix_net_probe64.c",))):
        subprocess.run(common + ["-Wl,-T," + str(lib / "unix64.ld"), str(lib / "crt1.o"),
                                compiler_objects["crtbegin"],
                                *(str(ROOT / "64bit/tests" / source) for source in sources),
                                f"-L{lib}", "-Wl,--start-group", "-lc", "-lgcc",
                                "-Wl,--end-group", compiler_objects["crtend"],
                                "-o", str(output)],
                       check=True, timeout=60)
    subprocess.run(common + ["-DEXEC_LAUNCHER64", "-Wl,-T," +
                            str(ROOT / "64bit/app64/app64.ld"),
                            str(ROOT / "64bit/tests/unix_exec_entry64.S"),
                            str(ROOT / "64bit/tests/unix_libc_launcher64.c"),
                            str(lib / "syscall64.o"), "-o", str(launcher)],
                   check=True, timeout=30)
    headers = subprocess.check_output([prefix + "-readelf", "-lW", str(probe)], text=True)
    if "TLS" not in headers or "INTERP" in headers or "DYNAMIC" in headers:
        raise AssertionError("expected a static ELF with TLS and no dynamic loader")
    if subprocess.check_output([prefix + "-nm", "-u", str(probe)], text=True).strip():
        raise AssertionError("undefined symbols in static probe")
    return probe, launcher, threads, net


def run_threads(console: LibcConsole) -> None:
    before = len(console.text())
    console.type("libclaunch threads")
    console._send(["ret"])
    for part in ("lifetimes", "mutexes", "conditions", "semaphores", "readers", "keys",
                 "processes", "cancellation", "memory", "streams",
                 "accounts", "PASS"):
        console.wait_seen(before, f"libc: PTHREAD {part}\n", 60)
    console.wait_seen(before, "종료 코드: 0\n", 20)
    # The thread that ran out of stack, in a child.
    if console.text()[before:].count("USER EXCEPTION") != 1:
        raise AssertionError(console.text()[before:])
    print("pthread lifetimes, synchronization, keys, signals, fork, exit, malloc: PASS")


def run_net(console: LibcConsole) -> None:
    peer = Peer()
    before = len(console.text())
    console.type(f"libclaunch net{peer.port}")
    console._send(["ret"])
    for part in ("local", "host", "cancellation", "names", "PASS"):
        console.wait_seen(before, f"libc: NET {part}\n", 40)
    console.wait_seen(before, "종료 코드: 0\n", 20)
    if peer.errors:
        raise AssertionError(f"host peer: {peer.errors}")
    print("sockets, options, messages, cancellation, hosts, services, DNS: PASS")


def run(sysroot: Path, aarch64: Path | None, ahci: bool, log: str, part: str) -> None:
    with tempfile.TemporaryDirectory(prefix="unix-libc64-") as temporary:
        folder = Path(temporary)
        probe, launcher, threads, net = build_probe(folder, "x86_64", sysroot)
        # Preserve the exact executable beside serial diagnostics for addr2line.
        Path(log).resolve().parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile({"threads": threads, "net": net}.get(part, probe),
                        str(Path(log).resolve()) + ".elf")
        if aarch64 is not None:
            build_probe(folder, "aarch64", aarch64)
        data = folder / "input.txt"
        data.write_bytes(b"libc-input\n")
        tree = folder / "ext2"
        (tree / "dir").mkdir(parents=True)
        (tree / "bin").mkdir()
        shutil.copy(probe, tree / "bin" / "libcprobe")
        shutil.copy(threads, tree / "bin" / "pthreadprobe")
        shutil.copy(net, tree / "bin" / "netprobe")
        (tree / "hello.txt").write_bytes(b"hello\n")
        (tree / "dir" / "note.txt").write_bytes(b"ext2\n")
        (tree / "etc").mkdir()
        (tree / "etc/passwd").write_text(PASSWD)
        (tree / "etc/group").write_text(GROUP)
        (tree / "etc/hosts").write_text(HOSTS)
        (tree / "etc/resolv.conf").write_text("# the probe's own\nnameserver 127.0.0.1\n")
        shutil.copy(ROOT / "64bit/unix64/etc/services", tree / "etc")
        image = folder / "disk.img"
        mkfat32_64.build(image, (ROOT / "build64/boot/mbr64.bin").read_bytes(),
                        (ROOT / "build64/boot/boot64.bin").read_bytes(),
                        (ROOT / "build64/boot/loader64.bin").read_bytes(),
                        (ROOT / "build64/kernel/kernel64-test.bin").read_bytes(),
                        (ROOT / "common/font/H04.FNT").read_bytes(),
                        [f"libclaunch={launcher}", f"libcprobe={probe}", f"libc.txt={data}"],
                        ext2_root=tree)
        with LibcConsole(str(image), ahci, log) as console:
            if part in ("all", "threads"):
                run_threads(console)
            if part in ("all", "net"):
                run_net(console)
            if part in ("threads", "net"):
                return
            console.setup_windows()
            before = len(console.text())
            for index in range(2):
                console.focus(index)
                console.type(f"libclaunch {index + 1}")
                console.modes[index] = console.hangul
                console._send(["ret"])
                console.wait_seen(before, f"libc {index + 1}: SIGNAL PASS\n", 90)
                console.wait_seen(before, f"libc {index + 1}: TTY PASS\n", 20)
                console.wait_seen(before, f"libc {index + 1}: PTY PASS\n", 20)
                console.wait_seen(before, f"libc {index + 1}: POLL PASS\n", 20)
                times = re.findall(r": TIME (\d+)\n", console.text())
                if not times or abs(int(times[-1]) - time.time()) > 90:
                    raise AssertionError(f"wall clock of the guest: {times}")
                console.wait_seen(before, f"libc {index + 1}: FORK PASS\n", 90)
                console.wait_seen(before, f"libc {index + 1}: WAIT\n", 20)
            for index in range(2):
                console.focus(index)
                offset = len(console.text())
                console.type("ok")
                console._send(["ret"])
                console.wait_seen(offset, f"libc {index + 1}: PASS\n", 20)
                console.wait_seen(offset, f"libc {index + 1}: ATEXIT\n", 20)
                console.wait_seen(offset, "libc: DTOR\n", 20)
                console.wait_seen(offset, "종료 코드: 37\n", 20)
            output = console.text()[before:]
            # Three rounds of each probe write one line through /dev/tty.
            if (output.count("종료 코드: 37") != 2 or "FAIL" in output or
                    output.count("libc: DEVTTY\n") != 6 or
                    output.count("USER EXCEPTION") != 2):
                raise AssertionError(output)
        # QEMU is gone without a shutdown: still mounted read-write, yet every
        # write is already on disk.
        # Each probe round leaves a file, a hard link to it and a moved
        # directory; the unlinked open file and the removed one are gone.
        runs = [f"{identifier}-{round}" for identifier in (1, 2) for round in (0, 1, 2)]
        names = tuple(f"/dir/o{run}" for run in runs) + tuple(f"/l{run}" for run in runs)
        folders = tuple(f"/dir/D{run}" for run in runs)
        files = mkfat32_64.verify_ext2(image, "not clean", ("/hello.txt",) + names + folders)
        expected = b"ext2-out\n" + bytes(5000 - 9) + b"!"
        if (files["/hello.txt"] != b"HEllo\n" or any(files[name] != expected for name in names)
                or any(len(files[folder]) != (8192 if folder.endswith("-0") else 4096)
                       or b".." not in files[folder]
                       for folder in folders)):
            raise AssertionError(f"ext2 contents after the probe: {files!r}")
        print("mlibc startup, constructors, auxv, alloc, stdio, files, futex timeout, "
              "TLS/errno isolation, fork/exec/wait/OFD, child fault, internal signal/FP return, "
              "atexit, ext2 writes and names: PASS")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sysroot", type=Path, required=True)
    parser.add_argument("--aarch64-sysroot", type=Path)
    parser.add_argument("--ahci", action="store_true")
    parser.add_argument("--part", choices=("all", "main", "threads", "net"), default="all")
    parser.add_argument("--log", default="/tmp/mowkow-unix-libc64.log")
    args = parser.parse_args()
    run(args.sysroot.resolve(), args.aarch64_sysroot, args.ahci, args.log, args.part)


if __name__ == "__main__":
    main()
