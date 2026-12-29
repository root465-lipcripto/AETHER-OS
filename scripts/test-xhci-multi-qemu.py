#!/usr/bin/env python3
"""Verify simultaneous keyboard and mouse delivery through separate xHCI slots."""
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
    if firmware not in ("BIOS", "UEFI"):
        raise SystemExit("AETHER_XHCI_FIRMWARE must be BIOS or UEFI")
    hotplug_speed = os.environ.get("AETHER_XHCI_HOTPLUG_SPEED", "high").lower()
    if hotplug_speed not in ("high", "full"):
        raise SystemExit("AETHER_XHCI_HOTPLUG_SPEED must be high or full")
    hotplug_speed_id = 3 if hotplug_speed == "high" else 1
    hotplug_usb_version = 2 if hotplug_speed == "high" else 1
    image = ROOT / "build/AETHER-system.raw"
    if not image.is_file():
        raise SystemExit("missing GPT system disk; run make system-disk first")
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="xhci-multi-") as directory:
        work = Path(directory)
        serial_path, qmp_path = work / "serial.log", work / "qmp"
        machine = "pc,i8042=off" if firmware == "BIOS" else "q35,i8042=off"
        command = [qemu, "-machine", machine, "-cpu", cpu, "-smp", "1",
                   "-m", "256M", "-display", "none", "-monitor", "none",
                   "-serial", f"file:{serial_path}", "-qmp",
                   f"unix:{qmp_path},server=on,wait=off", "-no-reboot", "-no-shutdown",
                   "-device", "qemu-xhci,id=xhci", "-device",
                   "usb-kbd,id=hidkbd,bus=xhci.0", "-device",
                   "usb-mouse,id=hidmouse,bus=xhci.0", "-drive",
                   f"if=none,id=system,format=raw,snapshot=on,file={image}",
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
            raise AssertionError(f"missing serial marker {marker!r}: {bytes(output[-2200:])!r}")

        def wait_serial_after(start: int, marker: bytes, timeout: float = 5.0) -> None:
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline and process.poll() is None:
                read_serial()
                if marker in output[start:]:
                    return
                time.sleep(0.05)
            read_serial()
            raise AssertionError(f"missing new serial marker {marker!r}: "
                                 f"{bytes(output[-2200:])!r}")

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
                wait_serial(b"AETHER XHCI DEVICE DESCRIPTOR READ port=5 slot=1")
                wait_serial(b"AETHER XHCI DEVICE DESCRIPTOR READ port=6 slot=2")
                wait_serial(b"AETHER XHCI BOOT HID interface=0 protocol=1")
                wait_serial(b"AETHER XHCI BOOT HID interface=0 protocol=2")
                wait_serial(b"AETHER USER COMPOSITOR SERVICE READY")
                events = [
                    {"type": "key", "data": {"down": True,
                     "key": {"type": "qcode", "data": "a"}}},
                    {"type": "rel", "data": {"axis": "x", "value": 12}},
                    {"type": "rel", "data": {"axis": "y", "value": -7}},
                    {"type": "btn", "data": {"button": "left", "down": True}},
                ]
                action("input-send-event", {"events": events})
                wait_serial(b"AETHER XHCI MSI-X event interrupt handled",
                            timeout=2.0)
                wait_serial(b"AETHER XHCI HID keyboard input observed", timeout=5.0)
                wait_serial(b"AETHER XHCI HID mouse input observed dx=12 dy=7 buttons=1",
                            timeout=5.0)
                action("input-send-event", {"events": [
                    {"type": "key", "data": {"down": False,
                     "key": {"type": "qcode", "data": "a"}}}]})
                action("device_del", {"id": "hidmouse"})
                wait_serial(b"AETHER XHCI DEVICE DISCONNECTED port=6 slot=2 disable pending",
                            timeout=5.0)
                wait_serial(b"AETHER XHCI SLOT RELEASED port=6 slot=2 DMA reclaimed",
                            timeout=5.0)
                start = len(output)
                action("input-send-event", {"events": [
                    {"type": "key", "data": {"down": True,
                     "key": {"type": "qcode", "data": "b"}}}]})
                wait_serial_after(start, b"AETHER XHCI HID transfer completion code=")
                start = len(output)
                action("input-send-event", {"events": [
                    {"type": "key", "data": {"down": False,
                     "key": {"type": "qcode", "data": "b"}}}]})
                wait_serial_after(start, b"AETHER XHCI HID transfer completion code=")
                action("device_add", {"driver": "usb-mouse", "id": "hotmouse",
                                       "bus": "xhci.0",
                                       "usb_version": hotplug_usb_version})
                wait_serial(b"AETHER XHCI HOTPLUG PORT RESET READY port=",
                            timeout=5.0)
                if b"AETHER XHCI HOTPLUG PORT RESET READY port=" not in output or \
                        f" speed={hotplug_speed_id} enable slot pending".encode() not in output:
                    raise AssertionError(f"hotplug reset did not report {hotplug_speed} speed: "
                                         f"{bytes(output[-1800:])!r}")
                wait_serial(b"AETHER XHCI HOTPLUG SLOT ENABLED port=", timeout=5.0)
                match = re.search(rb"AETHER XHCI HOTPLUG SLOT ENABLED port=(\d+) "
                                  rb"slot=(\d+) speed=(\d+) address pending", output)
                if match and int(match.group(3)) != hotplug_speed_id:
                    match = None
                if not match:
                    raise AssertionError(f"hotplug slot was not enabled: "
                                         f"{bytes(output[-1800:])!r}")
                new_slot = int(match.group(2))
                wait_serial(b"AETHER XHCI HOTPLUG DEVICE ADDRESSED port=", timeout=5.0)
                address_match = re.search(
                    rb"AETHER XHCI HOTPLUG DEVICE ADDRESSED port=(\d+) slot=(\d+) "
                    rb"speed=(\d+) endpoint 0 ready", output)
                if address_match and int(address_match.group(3)) != hotplug_speed_id:
                    address_match = None
                if not address_match or int(address_match.group(2)) != new_slot:
                    raise AssertionError(f"hotplug Address Device failed: "
                                         f"{bytes(output[-1800:])!r}")
                wait_serial(b"AETHER XHCI HOTPLUG HID READY port=", timeout=5.0)
                hid_match = re.search(
                    rb"AETHER XHCI HOTPLUG HID READY port=(\d+) slot=(\d+) "
                    rb"speed=(\d+) endpoint configured", output)
                if hid_match and int(hid_match.group(3)) != hotplug_speed_id:
                    hid_match = None
                if not hid_match or int(hid_match.group(2)) != new_slot:
                    raise AssertionError(f"hotplug HID enumeration failed: "
                                         f"{bytes(output[-1800:])!r}")
                start = len(output)
                action("input-send-event", {"events": [
                    {"type": "rel", "data": {"axis": "x", "value": 9}},
                    {"type": "rel", "data": {"axis": "y", "value": -4}},
                    {"type": "btn", "data": {"button": "left", "down": True}},
                ]})
                wait_serial_after(
                    start, b"AETHER XHCI HID mouse input observed dx=9 dy=4 buttons=1",
                    timeout=5.0)
                print(f"{firmware}: separate xHCI slots delivered keyboard and mouse input "
                      "simultaneously with i8042 disabled; QMP mouse removal completed "
                      "Disable Slot and DMA reclamation, keyboard input continued, and "
                      "a replacement mouse completed root-port reset, Enable Slot, "
                      f"Address Device at {hotplug_speed}-speed, descriptor/configuration "
                      "transfers, HID setup "
                      "and delivered its injected mouse report")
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
