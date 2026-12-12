#!/usr/bin/env python3
"""Exercise the legacy VirtIO-net driver over QEMU's framed socket backend."""

from __future__ import annotations

import os
import argparse
import selectors
import shutil
import socket
import struct
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAC = bytes.fromhex("525400123456")
QEMU = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")


def checksum(data: bytes) -> int:
    if len(data) & 1:
        data += b"\0"
    total = sum((data[i] << 8) | data[i + 1] for i in range(0, len(data), 2))
    while total >> 16:
        total = (total & 0xffff) + (total >> 16)
    return (~total) & 0xffff


def frame_read(connection: socket.socket, timeout: float) -> bytes:
    connection.settimeout(timeout)
    size = struct.unpack("!I", receive_exact(connection, 4))[0]
    if size < 14 or size > 2048:
        raise RuntimeError(f"invalid QEMU socket frame length: {size}")
    return receive_exact(connection, size)


def receive_exact(connection: socket.socket, size: int) -> bytes:
    chunks = bytearray()
    while len(chunks) < size:
        part = connection.recv(size - len(chunks))
        if not part:
            raise RuntimeError("QEMU network socket closed while reading a frame")
        chunks.extend(part)
    return bytes(chunks)


def frame_write(connection: socket.socket, frame: bytes) -> None:
    connection.sendall(struct.pack("!I", len(frame)) + frame)


def inbound_ipv4_frame() -> bytes:
    payload = b"AETHER-RX"
    header = bytearray(20)
    header[0] = 0x45
    struct.pack_into("!H", header, 2, len(header) + len(payload))
    struct.pack_into("!H", header, 4, 1)
    header[8] = 64
    header[9] = 17
    header[12:16] = bytes((192, 0, 2, 1))
    header[16:20] = bytes((198, 51, 100, 2))
    struct.pack_into("!H", header, 10, checksum(bytes(header)))
    ethernet = MAC + bytes.fromhex("020000000001") + b"\x08\x00"
    return ethernet + bytes(header) + payload


def wait_serial(process: subprocess.Popen[bytes], selector: selectors.BaseSelector,
                serial: bytearray, marker: bytes, timeout: float) -> None:
    deadline = time.monotonic() + timeout
    while marker not in serial:
        if process.poll() is not None:
            raise RuntimeError(f"QEMU exited {process.returncode}; serial:\n"
                               f"{serial.decode(errors='replace')}")
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise RuntimeError(f"timed out waiting for {marker.decode()}; serial:\n"
                               f"{serial.decode(errors='replace')}")
        if selector.select(min(remaining, 0.2)):
            chunk = os.read(process.stdout.fileno(), 4096)
            if chunk:
                serial.extend(chunk)
                for failure in (b"AETHER VIRTIO NET INIT FAILED",
                                b"AETHER VIRTIO NET RX/TX TEST FAILED",
                                b"KERNEL PANIC"):
                    if failure in serial:
                        raise RuntimeError(f"kernel failure marker {failure.decode()};\n"
                                           f"serial:\n{serial.decode(errors='replace')}")


def run_guest(firmware: str) -> None:
    env = {**os.environ, "AETHER_TEST_VIRTIO_NET": "1"}
    image = ROOT / "build" / "AETHER.img"
    if firmware == "uefi":
        subprocess.run([str(ROOT / "scripts" / "build-uefi.sh")], cwd=ROOT,
                       env=env, check=True)
        image = ROOT / "build" / "AETHER-UEFI.img"
    else:
        subprocess.run([str(ROOT / "scripts" / "build.sh")], cwd=ROOT,
                       env=env, check=True)
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", 0))
    listener.listen(1)
    port = listener.getsockname()[1]
    command = [QEMU, "-machine", "q35" if firmware == "uefi" else "pc",
        "-cpu", os.environ.get("AETHER_QEMU_CPU", "qemu64"), "-m", "256M"]
    if firmware == "uefi":
        code = Path(os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd"))
        vars_source = Path(os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd"))
        if not code.is_file() or not vars_source.is_file():
            raise RuntimeError("UEFI mode requires AETHER_OVMF_CODE and AETHER_OVMF_VARS")
        vars_copy = ROOT / "build" / "OVMF_VARS.virtio-net.fd"
        shutil.copyfile(vars_source, vars_copy)
        command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                    "-drive", f"if=pflash,unit=1,format=raw,file={vars_copy}"]
    command += [
        "-drive", f"format=raw,file={image},if=ide",
        "-netdev", f"socket,id=net0,connect=127.0.0.1:{port}",
        "-device", f"virtio-net-pci,netdev=net0,disable-modern=on,mac={MAC.hex(':')}",
        "-display", "none", "-serial", "stdio", "-monitor", "none",
        "-no-reboot", "-no-shutdown",
    ]
    process = subprocess.Popen(command, cwd=ROOT, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT)
    assert process.stdout is not None
    selector = selectors.DefaultSelector()
    selector.register(process.stdout, selectors.EVENT_READ)
    serial = bytearray()
    connection: socket.socket | None = None
    try:
        listener.settimeout(8)
        connection, _ = listener.accept()
        connection.settimeout(8)
        wait_serial(process, selector, serial, b"AETHER VIRTIO NET RX READY", 8)
        outgoing = frame_read(connection, 8)
        if outgoing[:6] != b"\xff" * 6 or outgoing[6:12] != MAC or \
                outgoing[12:14] != b"\x88\xb5" or b"AETHER-TX" not in outgoing:
            raise RuntimeError(f"unexpected guest Ethernet transmit frame: {outgoing.hex()}")
        frame_write(connection, inbound_ipv4_frame())
        wait_serial(process, selector, serial,
                    b"VirtIO network RX/TX integration test: PASS", 8)
        print(f"VirtIO-net legacy TX/RX passed through QEMU {firmware.upper()} socket backend")
    finally:
        if connection is not None:
            connection.close()
        listener.close()
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        selector.close()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--firmware", choices=("bios", "uefi", "both"), default="bios")
    args = parser.parse_args()
    firmware_modes = ("bios", "uefi") if args.firmware == "both" else (args.firmware,)
    for firmware in firmware_modes:
        run_guest(firmware)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"VirtIO-net QEMU test failed: {error}", file=sys.stderr)
        raise SystemExit(1)
