#!/usr/bin/env python3
"""Verify boot-keyboard reports through xHCI with the legacy controller absent."""
import json
import os
from pathlib import Path
import re
import shutil
import socket
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def main() -> None:
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    cpu = os.environ.get("AETHER_QEMU_CPU", "EPYC-v4")
    firmware = os.environ.get("AETHER_XHCI_FIRMWARE", "BIOS").upper()
    irq_expected = os.environ.get("AETHER_XHCI_IRQ_EXPECTED", "1") != "0"
    if firmware not in ("BIOS", "UEFI"):
        raise SystemExit("AETHER_XHCI_FIRMWARE must be BIOS or UEFI")
    speed = os.environ.get("AETHER_XHCI_KEYBOARD_SPEED", "high").lower()
    if speed not in ("high", "full"):
        raise SystemExit("AETHER_XHCI_KEYBOARD_SPEED must be high or full")
    speed_id = 3 if speed == "high" else 1
    usb_version = 2 if speed == "high" else 1
    expected_interval = 7 if speed == "high" else 10
    image = ROOT / "build/AETHER-system.raw"
    if not image.is_file():
        raise SystemExit("missing GPT system disk; run make system-disk first")
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="xhci-hid-") as directory:
        work = Path(directory)
        serial_path, qmp_path = work / "serial.log", work / "qmp"
        machine = "pc,i8042=off" if firmware == "BIOS" else "q35,i8042=off"
        command = [qemu, "-machine", machine, "-cpu", cpu, "-smp", "1",
                   "-m", "256M", "-display", "none", "-monitor", "none",
                   "-serial", f"file:{serial_path}", "-qmp",
                   f"unix:{qmp_path},server=on,wait=off", "-no-reboot", "-no-shutdown",
                   "-device", "qemu-xhci,id=xhci", "-device",
                   f"usb-kbd,id=hidkbd,bus=xhci.0,usb_version={usb_version}",
                   "-drive", f"if=none,id=system,format=raw,snapshot=on,file={image}",
                   "-device", "virtio-blk-pci,drive=system,disable-legacy=on,bootindex=1"]
        if firmware == "UEFI":
            code = Path(os.environ.get("AETHER_OVMF_CODE",
                                      "/usr/share/edk2/ovmf/OVMF_CODE.fd"))
            variables = Path(os.environ.get("AETHER_OVMF_VARS",
                                           "/usr/share/edk2/ovmf/OVMF_VARS.fd"))
            if not code.is_file() or not variables.is_file():
                raise SystemExit("UEFI test requires OVMF code and variable files; "
                                 "set AETHER_OVMF_CODE and AETHER_OVMF_VARS")
            var_copy = work / "OVMF_VARS.fd"
            shutil.copyfile(variables, var_copy)
            command[1:1] = ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                            "-drive", f"if=pflash,unit=1,format=raw,file={var_copy}"]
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
                wait_serial(b"AETHER XHCI MSI-X event interrupts enabled" if irq_expected
                            else b"AETHER XHCI timer polling fallback active",
                            timeout=5.0)
                descriptor = re.search(
                    rb"AETHER XHCI DEVICE DESCRIPTOR READ port=\d+ slot=\d+ "
                    rb"speed=(\d+) bytes=(?:8|18) ep0-max-packet=\d+ vid=[0-9a-f]+ "
                    rb"pid=[0-9a-f]+ hid-stage=4", output)
                hid = re.search(
                    rb"AETHER XHCI BOOT HID interface=\d+ protocol=1 endpoint=81 "
                    rb"max-packet=8 interval=(\d+) configuration=\d+", output)
                if not descriptor or int(descriptor.group(1)) != speed_id or \
                        not hid or int(hid.group(1)) != expected_interval:
                    raise AssertionError(f"USB keyboard did not enumerate at {speed} speed: "
                                         f"{bytes(output[-1800:])!r}")
                # Inject only after the keyboard is configured and its first
                # interrupt-IN TRB is pending, as in QEMU's xHCI qtest.
                key_event("a", True)
                wait_serial(b"AETHER XHCI HID transfer completion code=", timeout=5.0)
                if irq_expected:
                    wait_serial(b"AETHER XHCI MSI-X event interrupt handled",
                                timeout=2.0)
                wait_serial(b"AETHER XHCI HID keyboard input observed", timeout=2.0)
                key_event("a", False)
                wait_serial(b"AETHER XHCI HID transfer completion code=1 count=2",
                            timeout=5.0)
                print(f"{firmware}: xHCI {speed}-speed USB keyboard delivered boot reports to the AETHER terminal "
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
