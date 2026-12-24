#!/usr/bin/env python3
"""Sockets on a disposable image.

tests/unix_socket_probe64.c checks itself; this boots it, types its modes, closes
the window of one that waits forever and is the other end of its connections,
through QEMU's user network. Nothing leaves the host.
"""
from __future__ import annotations

import argparse
import socket
import struct
import tempfile
import threading
import time
from pathlib import Path

from ext2_regression64 import build_image
from process_regression64 import ProcessConsole

LOCAL_MODES = {
    "streams": "flags, limits, half close and both directions at once",
    "names": "socket files, refusals, a full queue and permissions",
    "interrupts": "EINTR and restart of accept and receive",
    "exhaust": "tables that run out and recover",
    "races": "close and shutdown under threads that wait",
    "loopback": "TCP on this machine: errors, half close, resets, ports",
    "datagrams": "UDP on this machine: whole datagrams, peers, limits",
}
SLOW_SECONDS = 1.5


def pattern(size: int) -> bytes:
    """As stream64() in the probe."""
    return bytes((i * 7 + i // 251) & 0xFF for i in range(size))


class Peer:
    """A TCP server and a UDP echo on one port of 127.0.0.1."""

    def __init__(self) -> None:
        self.errors: list[str] = []
        self.listener = socket.socket()
        # Accepted sockets inherit it: a slow reader soon stops the sender.
        self.listener.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 16384)
        self.listener.bind(("127.0.0.1", 0))
        self.listener.listen(16)
        self.port = self.listener.getsockname()[1]
        self.datagrams = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.datagrams.bind(("127.0.0.1", self.port))
        for target in (self._accept, self._echo_datagrams):
            threading.Thread(target=target, daemon=True).start()

    def _echo_datagrams(self) -> None:
        while True:
            data, sender = self.datagrams.recvfrom(65536)
            self.datagrams.sendto(data, sender)

    def _accept(self) -> None:
        while True:
            connection, _ = self.listener.accept()
            threading.Thread(target=self._guarded, args=(connection,), daemon=True).start()

    def _guarded(self, connection: socket.socket) -> None:
        with connection:
            connection.settimeout(60)
            try:
                self._serve(connection)
            except (AssertionError, OSError) as error:
                self.errors.append(repr(error))

    def _serve(self, connection: socket.socket) -> None:
        request = connection.recv(1)
        if request == b"e":
            while data := connection.recv(65536):
                connection.sendall(data)
        elif request == b"s":
            time.sleep(SLOW_SECONDS)
            received = bytearray()
            while data := connection.recv(65536):
                received += data
            # The probe's nonblocking phase began with this request.
            assert received == pattern(len(received)), "slow reader got other bytes"
            connection.sendall(struct.pack("<I", len(received)))
        elif request == b"d":
            time.sleep(0.5)
            for digit in b"0123456789":
                connection.sendall(bytes([digit]))
                time.sleep(0.03)
        elif request == b"r":
            connection.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))


def free_port() -> int:
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        return probe.getsockname()[1]


def echo_client(port: int, index: int, errors: list[str]) -> None:
    data = pattern(20000 + index)
    try:
        with socket.create_connection(("127.0.0.1", port), 30) as connection:
            connection.settimeout(30)
            threading.Thread(target=lambda: (connection.sendall(data),
                                             connection.shutdown(socket.SHUT_WR))).start()
            received = bytearray()
            while part := connection.recv(65536):
                received += part
            assert received == data, f"client {index}: {len(received)} of {len(data)} bytes"
    except (AssertionError, OSError) as error:
        errors.append(repr(error))


class SocketConsole(ProcessConsole):
    def probe(self, mode: str) -> None:
        output = self.run(f"iolaunch {mode}")
        if f"socket: PASS {mode}\n" not in output or "종료 코드: 0\n" not in output:
            raise AssertionError(f"probe {mode}: {output!r}; see {self.log_path}")

    def outside(self) -> None:
        peer = Peer()
        self.probe(f"outside{peer.port}")
        if peer.errors:
            raise AssertionError(f"host peer: {peer.errors}")

    def inside(self, port: int, count: int = 6) -> None:
        """Hosts connect to the guest, more at once than its queue holds."""
        errors: list[str] = []
        before = len(self.text())
        self.type(f"iolaunch accept{count}")
        self._send(["ret"])
        self.wait_seen(before, "socket: LISTEN\n", 20)
        clients = [threading.Thread(target=echo_client, args=(port, i, errors))
                   for i in range(count)]
        for client in clients:
            client.start()
        for client in clients:
            client.join()
        if errors:
            raise AssertionError(f"host clients: {errors}")
        self.expect_exit(before, f"socket: PASS accept{count}\n")

    def close_waiting(self) -> None:
        self.setup_windows()
        for _ in range(2):
            before = self.start_app(3, "iolaunch block", "socket: WAIT\nsocket: WAIT\n")
            self.click_close(3)
            self.wait_seen(before, "종료 코드: 129\n", 20)
            self.reopen_last()
        self.focus(0)
        self.probe("streams")


def run(ahci: bool, log: str) -> None:
    with tempfile.TemporaryDirectory(prefix="socket-regression64-") as temporary:
        image = build_image(Path(temporary), "unix_socket_probe64.c")
        port = free_port()
        model = "e1000e" if ahci else "e1000"
        SocketConsole.network = [
            "-nic", f"user,model={model},hostfwd=tcp:127.0.0.1:{port}-:7"]
        with SocketConsole(str(image), ahci, log) as console:
            for mode, what in LOCAL_MODES.items():
                console.probe(mode)
                print(f"{what}: PASS", flush=True)
            console.outside()
            print("TCP and UDP with the host: slow, silent, resetting, absent: PASS", flush=True)
            console.inside(port)
            print("connections from the host, a full queue: PASS", flush=True)
            console.close_waiting()
            print("window close during accept and receive: PASS", flush=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ahci", action="store_true")
    parser.add_argument("--log", default="/tmp/mowkow-socket-64.log", help="serial log")
    args = parser.parse_args()
    run(args.ahci, args.log)


if __name__ == "__main__":
    main()
