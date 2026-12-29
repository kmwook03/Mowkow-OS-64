#!/usr/bin/env python3
"""Prepare verified image dependencies without changing the host installation."""
from __future__ import annotations

import argparse
import fcntl
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from prepare_busybox64 import SHA256 as BUSYBOX_SHA256
from stage_aarch64_boot import exchange_directories
from unix_mlibc64 import PORT, ROOT, build

CACHE = ROOT / "out/unix64"
BUSYBOX = "busybox-1.37.0.tar.bz2"


def fetch(target: Path, url: str, expected: str) -> None:
    if target.is_file() and hashlib.sha256(target.read_bytes()).hexdigest() == expected:
        return
    target.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target.parent) as directory:
        archive = Path(directory) / target.name
        print(f"{target.name} 내려받는 중", flush=True)
        subprocess.run(["curl", "-fsSL", "--proto", "=https", "--retry", "2",
                        "--max-time", "120", "-o", str(archive), url],
                       check=True, timeout=400)
        if hashlib.sha256(archive.read_bytes()).hexdigest() != expected:
            raise ValueError(f"{target.name} SHA-256 불일치")
        archive.replace(target)


def host_tools(offline: bool) -> None:
    if shutil.which("meson") and shutil.which("ninja"):
        return
    requirements = PORT / "host-tools.txt"
    version = hashlib.sha256(requirements.read_bytes()).hexdigest()[:16]
    tools = CACHE / f"tools-{version}"
    if not tools.exists():
        if offline:
            raise ValueError("오프라인 빌드에는 Meson과 Ninja가 필요합니다")
        with tempfile.TemporaryDirectory(dir=CACHE) as directory:
            stage = Path(directory) / "tools"
            subprocess.run([sys.executable, "-m", "pip", "install", "--no-deps",
                            "--disable-pip-version-check", "--only-binary=:all:",
                            "--require-hashes", "--target", str(stage), "-r", str(requirements)],
                           check=True, timeout=180)
            stage.rename(tools)
    os.environ["PATH"] = os.pathsep.join((str(tools / "bin"), os.environ["PATH"]))
    os.environ["PYTHONPATH"] = str(tools)


def cached_libc(architecture: str, sdk: Path, archives: Path | None) -> None:
    # Parallel architecture builds share the downloads, but compile independently.
    with (CACHE / ".inputs.lock").open("a") as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        host_tools(archives is not None)
        if archives is None:
            archives = CACHE / "archives"
            for name, source in json.loads((PORT / "sources.json").read_text()).items():
                fetch(archives / f"{name}.tar.gz", source["url"], source["sha256"])

    output = CACHE / architecture / "sysroot"
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as directory:
        work = Path(directory) / "work"
        try:
            build(archives.resolve(), work, architecture, 4, sdk.resolve())
        except (OSError, ValueError, subprocess.SubprocessError):
            if (work / "build.log").exists():
                log = output.parent / "build.log"
                shutil.copyfile(work / "build.log", log)
                print(f"{architecture} mlibc 빌드 실패. 로그 {log}", file=sys.stderr)
            raise
        staged = work / "sysroot"
        for name in ("libc.a", "crt1.o", "unix64.ld"):
            artifact = staged / "usr/lib" / name
            if not artifact.is_file():
                raise FileNotFoundError(artifact)
            artifact.touch()
        if output.exists():
            exchange_directories(staged, output)
        else:
            staged.rename(output)
    print(f"{architecture} mlibc 준비 완료 {output}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", choices=("busybox", "x86_64", "aarch64"))
    parser.add_argument("--archives", type=Path)
    parser.add_argument("--sdk", type=Path)
    args = parser.parse_args()
    CACHE.mkdir(parents=True, exist_ok=True)
    if args.target == "busybox":
        fetch(CACHE / "archives" / BUSYBOX, "https://busybox.net/downloads/" + BUSYBOX,
              BUSYBOX_SHA256)
    elif args.sdk:
        cached_libc(args.target, args.sdk, args.archives)
    else:
        parser.error("--sdk 필요")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        sys.exit(f"UNIX 빌드 준비 실패. {error}")
