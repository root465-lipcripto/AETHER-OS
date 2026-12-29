#!/usr/bin/env python3
"""Verify boot-keyboard reports through xHCI with the legacy controller absent."""
import json
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def main() -> None:
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    cpu = os.environ.get("AETHER_QEMU_CPU", "EPYC-v4")
    image = ROOT / "build/AETHER-system.raw"
    if not image.is_file():
        raise SystemExit("missing GPT system disk; run make system-disk first")
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="xhci-hid-") as directory:
        work = Path(directory)
        serial_path, qmp_path = work / "serial.log", work / "qmp"
        command = [qemu, "-machine", "pc,i8042=off", "-cpu", cpu, "-smp", "1",
                   "-m", "256M", "-display", "none", "-monitor", "none",
                   "-serial", f"file:{serial_path}", "-qmp",
                   f"unix:{qmp_path},server=on,wait=off", "-no-reboot", "-no-shutdown",
                   "-device", "qemu-xhci,id=xhci", "-device", "usb-kbd,id=hidkbd,bus=xhci.0",
                   "-drive", f"if=none,id=system,format=raw,snapshot=on,file={image}",
                   "-device", "virtio-blk-pci,drive=system,disable-legacy=on,bootindex=1"]
        process = subprocess.Popen(command, stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL)
        output = bytearray()

        def read_serial() -> None:
            if serial_path.is_file():
                data = serial_path.read_bytes()
                if len(data) > len(output):
                    output[:] = data

        def wait_serial(marker: bytes, timeout: float = 20.0) -> None:
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline and process.poll() is None:
                read_serial()
                if marker in output:
                    return
                time.sleep(0.05)
            read_serial()
            raise AssertionError(f"missing serial marker {marker!r}: {bytes(output[-1800:])!r}")

        try:
            deadline = time.monotonic() + 15.0
            while not qmp_path.exists() and time.monotonic() < deadline:
                if process.poll() is not None:
                    break
                time.sleep(0.05)
            if not qmp_path.exists():
                raise AssertionError("QEMU did not create its QMP socket")
            with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as connection:
                connection.settimeout(5)
                connection.connect(str(qmp_path))
                stream = connection.makefile("rwb", buffering=0)

                def reply() -> dict:
                    while True:
                        line = stream.readline()
                        if not line:
                            raise RuntimeError("QMP closed the connection")
                        message = json.loads(line)
                        if "event" not in message:
                            return message

                greeting = reply()
                if "QMP" not in greeting:
                    raise RuntimeError(f"invalid QMP greeting: {greeting!r}")

                def action(name: str, arguments: dict) -> None:
                    stream.write(json.dumps({"execute": name, "arguments": arguments}).encode() + b"\r\n")
                    response = reply()
                    if "return" not in response:
                        raise RuntimeError(f"QMP {name} failed: {response!r}")

                action("qmp_capabilities", {})
                def key_event(name: str, down: bool) -> None:
                    event = {"type": "key", "data": {"down": down,
                             "key": {"type": "qcode", "data": name}}}
                    action("input-send-event", {"events": [event]})

                wait_serial(b"AETHER XHCI HID polling active ep-state=")
                # Inject only after the keyboard is configured and its first
                # interrupt-IN TRB is pending, as in QEMU's xHCI qtest.
                key_event("a", True)
                wait_serial(b"AETHER XHCI HID transfer completion code=", timeout=5.0)
                wait_serial(b"AETHER XHCI HID keyboard input observed", timeout=2.0)
                key_event("a", False)
                wait_serial(b"AETHER XHCI HID transfer completion code=1 count=2",
                            timeout=5.0)
                print("BIOS: xHCI USB keyboard delivered boot reports to the AETHER terminal "
                      "with i8042 disabled")
                stream.close()
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


if __name__ == "__main__":
    main()
