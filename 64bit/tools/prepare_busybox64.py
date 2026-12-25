#!/usr/bin/env python3
"""Verify and configure the pinned BusyBox in a disposable build directory."""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from unix_libc_probe64 import unpack

ROOT = Path(__file__).resolve().parents[2]
PORT = ROOT / "64bit/unix64/busybox"
SHA256 = "3311dff32e746499f4df0d5df04d7eb396382d7e108bb9250e7b519b837043a4"
APPLETS = "ash cat chmod chown cp grep head id ln ls mkdir mv rm sed sh tail wc".split()


def configure(source: Path) -> None:
    config = PORT / "busybox.config"
    resolved = source / ".config"
    shutil.copyfile(config, resolved)
    env = dict(os.environ, LC_ALL="C", KCONFIG_NOTIMESTAMP="1")
    # Only build the upstream host generators here. A parent make's cross
    # flags, output directory and jobserver must not reach the host build.
    for key in ("MAKEFLAGS", "MFLAGS", "MAKEOVERRIDES", "CROSS_COMPILE", "ARCH",
                "KBUILD_OUTPUT", "KCONFIG_CONFIG", "O", "CC", "CFLAGS", "LDFLAGS"):
        env.pop(key, None)
    for target in ("oldconfig", "prepare"):
        subprocess.run(["make", "-s", target], cwd=source, env=env,
                       stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                       check=True, timeout=120)
        if resolved.read_bytes() != config.read_bytes():
            raise ValueError("BusyBox Kconfig changed the pinned configuration")
    table = (source / "include/applet_tables.h").read_text()
    names = re.findall(r"^#define APPLET_NO_(\w+) ", table, re.MULTILINE)
    if names != APPLETS:
        raise ValueError(f"unexpected BusyBox applets: {names}")


def prepare(archive: Path, output: Path) -> None:
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as temporary:
        source = Path(temporary) / "source"
        unpack(archive, source, SHA256)
        for patch in ("0001-mlibc.patch", "0002-korean.patch", "0003-streams.patch"):
            subprocess.run(["patch", "--batch", "--fuzz=0", "-p1", "-i", str(PORT / patch)],
                           cwd=source, check=True, timeout=30)
        configure(source)
        (source / ".prepared").write_text(SHA256 + "\n")
        if output.exists():
            if not (output / ".prepared").is_file():
                raise ValueError(f"refusing to replace an unrelated directory: {output}")
            shutil.rmtree(output)
        source.rename(output)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()
    output = args.output.resolve()
    if ROOT / "build64" not in output.parents or output.name != "busybox-upstream":
        parser.error("output must be a busybox-upstream directory under build64")
    prepare(args.archive, output)


if __name__ == "__main__":
    main()
