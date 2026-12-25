"""Exercise the x86 freestanding float shim under the user VM's size flags."""

from __future__ import annotations

import os
import platform
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]
SHIMS = ROOT / "64bit/src64/mpport/libc"


@unittest.skipUnless(platform.machine() in ("x86_64", "AMD64"), "x86 SSE2 and x87")
class MpportMath64Test(unittest.TestCase):
    def test_floor_and_negative_powers(self) -> None:
        with tempfile.TemporaryDirectory(prefix="mpport-math-") as temporary:
            folder = Path(temporary)
            source, binary = folder / "probe.c", folder / "probe"
            source.write_text("""
#include <math.h>
int main(void)
{
    if (floor(1.75) != 1 || floor(-1.25) != -2 || floor(-1) != -1) return 1;
    if (!signbit(floor(-0.0)) || floor(-0x1p-1074) != -1) return 2;
    if (floor(0x1p52) != 0x1p52 || floor(-0x1p52) != -0x1p52) return 3;
    if (floor(INFINITY) != INFINITY || !isnan(floor(NAN))) return 4;
    if (pow(-2, 3) != -8 || pow(-2, -2) != 0.25 || !isnan(pow(-2, 0.5))) return 5;
    if (pow(-1, 0x1p64) != 1 || pow(-1, -0x1p64) != 1) return 6;
    return 0;
}
""")
            subprocess.run([os.environ.get("HOST_CC", "cc"), "-Os", "-ffreestanding",
                            "-fsanitize=float-cast-overflow", "-fno-sanitize-recover=all",
                            "-I", SHIMS, source, SHIMS / "math.c", "-o", binary],
                           check=True, timeout=30)
            subprocess.run([binary], check=True, timeout=5)
