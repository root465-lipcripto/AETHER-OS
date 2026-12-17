#!/usr/bin/env python3
from __future__ import annotations

import json
import os
import socket
import subprocess
import sys
import time
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 5:
        raise SystemExit("usage: test-keyboard-qemu.py QEMU BIOS_IMAGE AFS_IMAGE LOG")
    qemu, bios, afs, log_name = sys.argv[1:]
    log = Path(log_name)
    serial_path = str(log.with_suffix(".serial.sock"))
    qmp_path = str(log.with_suffix(".qmp.sock"))
    for path in (serial_path, qmp_path):
        try:
            os.unlink(path)
        except FileNotFoundError:
            pass
    command = [
        qemu, "-machine", "pc", "-cpu", "qemu64", "-m", "256M",
        "-drive", f"format=raw,file={bios},if=ide",
        "-drive", f"if=none,id=afs0,format=raw,file={afs}",
        "-device", "virtio-blk-pci,drive=afs0,disable-modern=on",
        "-display", "none", "-chardev", f"socket,id=serial0,path={serial_path},server=on,wait=on",
        "-serial", "chardev:serial0", "-qmp", f"unix:{qmp_path},server=on,wait=off",
        "-monitor", "none", "-no-reboot", "-no-shutdown",
    ]
    output = bytearray()
    process = None
    serial = qmp = None
    try:
        with log.open("wb") as logfile:
            process = subprocess.Popen(command, stdout=logfile, stderr=subprocess.STDOUT)

            def connect(path: str, wait: bool) -> socket.socket:
                deadline = time.monotonic() + 12.0
                while time.monotonic() < deadline:
                    if process.poll() is not None:
                        raise RuntimeError(f"QEMU exited unexpectedly: {process.returncode}")
                    client = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                    try:
                        client.connect(path)
                        client.settimeout(0.3)
                        return client
                    except (FileNotFoundError, ConnectionRefusedError):
                        client.close()
                        time.sleep(0.05)
                raise TimeoutError(f"timed out connecting to {path}")

            serial = connect(serial_path, True)
            qmp = connect(qmp_path, False)
            qmp_file = qmp.makefile("rwb", buffering=0)

            def qmp_read() -> dict:
                while True:
                    line = qmp_file.readline()
                    if not line:
                        raise RuntimeError("QMP socket closed")
                    message = json.loads(line)
                    if "event" not in message:
                        return message

            greeting = qmp_read()
            if "QMP" not in greeting:
                raise RuntimeError("QMP greeting was not received")
            qmp_file.write(b'{"execute":"qmp_capabilities"}\r\n')
            if "return" not in qmp_read():
                raise RuntimeError("QMP capabilities negotiation failed")

            def wait_for(marker: bytes, timeout: float) -> None:
                deadline = time.monotonic() + timeout
                while marker not in output:
                    if process.poll() is not None:
                        raise RuntimeError(f"QEMU exited before marker {marker!r}")
                    if time.monotonic() >= deadline:
                        raise TimeoutError(f"timed out waiting for serial marker {marker!r}")
                    serial.settimeout(min(0.2, deadline - time.monotonic()))
                    try:
                        data = serial.recv(4096)
                    except TimeoutError:
                        continue
                    if not data:
                        raise RuntimeError("QEMU closed the serial socket")
                    output.extend(data)
                    logfile.write(data)
                    logfile.flush()

            def key(name: str) -> None:
                command_bytes = json.dumps({"execute": "send-key", "arguments": {
                    "keys": [{"type": "qcode", "data": name}], "hold-time": 80
                }}).encode() + b"\r\n"
                qmp_file.write(command_bytes)
                if "return" not in qmp_read():
                    raise RuntimeError(f"QMP rejected key {name}")
                time.sleep(0.12)

            wait_for(b"AETHER AFS user session started", 15.0)
            wait_for(b"aether> ", 15.0)
            for name in ("v", "e", "r", "s", "i", "o", "n", "ret"):
                key(name)
            wait_for(b"AETHER ABI v1", 5.0)
            for name in ("e", "x", "i", "t", "ret"):
                key(name)
            wait_for(b"AETHER AFS user session ended", 8.0)
            if b"AETHER PS2 IRQ1 keys=13" not in output:
                raise RuntimeError("13 translated keyboard make codes were not counted")
            if b"AETHER UART IRQ4 bytes=0" not in output:
                raise RuntimeError("test input unexpectedly arrived over UART")
    except Exception as error:
        print(f"PS/2 keyboard QEMU test failed: {error}", file=sys.stderr)
        if output:
            print(output.decode("latin-1", errors="replace"), file=sys.stderr)
        elif log.exists():
            print(log.read_text(errors="replace"), file=sys.stderr)
        return 1
    finally:
        if serial is not None:
            serial.close()
        if qmp is not None:
            qmp.close()
        if process is not None and process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=2.0)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        for path in (serial_path, qmp_path):
            try:
                os.unlink(path)
            except FileNotFoundError:
                pass
    print(f"PS/2 IRQ1 keyboard input passed; serial log: {log}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
