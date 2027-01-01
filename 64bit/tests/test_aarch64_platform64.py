from __future__ import annotations

import os
import subprocess
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


class Aarch64Platform64Test(unittest.TestCase):
    def test_boot_gui_keyboard_and_explicit_storage_probes(self) -> None:
        self.run_native(
            "aarch64_boot_smoke64_host.c",
            ("arch/aarch64/boot_smoke64.c", "arch/aarch64/usb_smoke64.c",
             "arch/aarch64/usbhid64.c", "lib/fifo64.c",
             "kernel/sheet64.c", "kernel/framebuffer64.c", "kernel/window64.c",
             "drivers/graphic64.c", "lib/draw64.c", "lib/hangul64.c", "lib/utf864.c"),
            ("-DMOWKOW64_BOOT_TESTS=1",),
        )

    def test_deadline_arithmetic_and_diagnostic_retention(self) -> None:
        self.run_native("aarch64_poll64_host.c")

    def test_virt_dtb_bounds_and_device_ranges(self) -> None:
        self.run_native("aarch64_dtb64_host.c", ("arch/aarch64/virt/dtb64.c",))

    def test_virtio_input_reports_and_loss(self) -> None:
        self.run_native("aarch64_input_event64_host.c",
                        ("arch/aarch64/virt/input_event64.c", "arch/aarch64/keyboard64.c"))

    def test_virtio_input_queues_and_device_isolation(self) -> None:
        self.run_native("aarch64_virtio_input64_host.c",
                        ("arch/aarch64/virt/virtio64.c", "arch/aarch64/virt/virtio_input64.c"),
                        ("-DAARCH64_IO_HOST_TEST", "-DKERNEL_RAM_BASE64=0x40000000"))

    def test_virtio_split_queue_and_reset(self) -> None:
        self.run_native("aarch64_virtio64_host.c", ("arch/aarch64/virt/virtio64.c",
                                                    "arch/aarch64/virt/virtio_blk64.c"),
                        ("-DAARCH64_IO_HOST_TEST", "-DKERNEL_RAM_BASE64=0x40000000"))

    def test_virt_ramfb_directory_dma_and_capacity(self) -> None:
        self.run_native("aarch64_ramfb64_host.c",
                        ("kernel/framebuffer64.c", "drivers/graphic64.c"),
                        ("-DAARCH64_IO_HOST_TEST", "-DKERNEL_RAM_BASE64=0x40000000"))

    def test_virt_uart_aliases_and_tx_timeout(self) -> None:
        self.run_native("aarch64_pl011_64_host.c")

    def test_mailbox_validation_timeout_and_dma_ownership(self) -> None:
        self.run_native("aarch64_mailbox64_host.c")

    def test_pcie_bar_dma_validation_and_register_rollback(self) -> None:
        self.run_native("aarch64_pcie64_host.c")

    def test_gic_cpu_interface_and_timer_groups(self) -> None:
        self.run_native("aarch64_gic64_host.c", ("arch/aarch64/gic64.c",),
                        ("-DAARCH64_IO_HOST_TEST",))

    def test_mmu_mapping_failure_and_cache_boundaries(self) -> None:
        for base in ("0", "0x40000000"):
            flags = ("-D__aarch64__", f"-DKERNEL_RAM_BASE64={base}")
            if base != "0":
                flags += ("-DTEST_VIRT64",)
            with self.subTest(base=base):
                self.run_native("aarch64_mmu64_host.c", ("kernel/memory64.c",), flags)

    def run_native(self, fixture: str, sources: tuple[str, ...] = (),
                   defines: tuple[str, ...] = ()) -> None:
        with tempfile.TemporaryDirectory(prefix="aarch64-platform64-") as temporary:
            executable = Path(temporary) / "platform64_host"
            subprocess.run(
                [os.environ.get("HOST_CC", "cc"), "-O2", "-std=c11", "-Wall",
                 "-Wextra", "-Werror", "-fsanitize=undefined",
                 "-fno-sanitize-recover=all", "-ffunction-sections", "-fdata-sections",
                 *defines, "-idirafter", str(ROOT / "64bit/src64/include"),
                 str(ROOT / "64bit/tests" / fixture),
                 *(str(ROOT / "64bit/src64" / source) for source in sources),
                 "-Wl,--gc-sections", "-o", str(executable)],
                check=True, cwd=ROOT,
            )
            subprocess.run([str(executable)], check=True, cwd=ROOT, timeout=10)


if __name__ == "__main__":
    unittest.main()
