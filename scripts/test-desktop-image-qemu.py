#!/usr/bin/env python3
"""Launch the desktop applications from the actual development volume."""
import argparse
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--system-disk", action="store_true",
                        help="boot the GPT system disk instead of separate development images")
    args = parser.parse_args()
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    code = os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd")
    variables = os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd")
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="desktop-") as temporary:
        work = Path(temporary)
        shutil.copyfile(variables, work / "vars.fd")
        serial = work / "serial.log"
        qmp = work / "q"
        command = [qemu, "-machine", "q35", "-cpu", os.environ.get("AETHER_QEMU_CPU", "qemu64"),
                   "-smp", "1", "-m", "256M", "-display", "none", "-monitor", "none",
                   "-serial", f"file:{serial}", "-qmp", f"unix:{qmp},server=on,wait=off",
                   "-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                   "-drive", f"if=pflash,unit=1,format=raw,file={work / 'vars.fd'}"]
        if args.system_disk:
            command += ["-drive", f"if=none,id=system,format=raw,snapshot=on,file={ROOT / 'build/AETHER-system.raw'}",
                        "-device", "virtio-blk-pci,drive=system,disable-legacy=on,bootindex=1"]
        else:
            command += ["-drive", f"format=raw,snapshot=on,file={ROOT / 'build/AETHER-UEFI.img'},if=ide",
                        "-drive", f"if=none,id=afs0,format=raw,snapshot=on,file={ROOT / 'build/AETHER-desktop.afs'}",
                        "-device", "virtio-blk-pci,drive=afs0,disable-modern=on"]
        command += ["-no-reboot", "-no-shutdown"]
        with (work / "errors").open("wb") as errors:
            process = subprocess.Popen(command, stdout=errors, stderr=errors)
            try:
                def wait_for(marker):
                    deadline = time.monotonic() + 40
                    while time.monotonic() < deadline and process.poll() is None:
                        data = serial.read_bytes() if serial.exists() else b""
                        if marker in data:
                            return
                        time.sleep(0.1)
                    raise AssertionError(f"Missing {marker!r}: {data[-1500:]!r}")

                wait_for(b"AETHER USER COMPOSITOR SERVICE READY")
                with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as connection:
                    connection.settimeout(10)
                    connection.connect(str(qmp))
                    with connection.makefile("rwb", buffering=0) as stream:
                        def reply():
                            while True:
                                line = stream.readline()
                                if not line:
                                    raise RuntimeError("QMP closed")
                                message = json.loads(line)
                                if "event" not in message:
                                    return message

                        if "QMP" not in reply():
                            raise RuntimeError("Missing QMP greeting")

                        def action(name, arguments):
                            stream.write(json.dumps({"execute": name, "arguments": arguments}).encode() + b"\r\n")
                            response = reply()
                            if "return" not in response:
                                raise RuntimeError(response)

                        def move(dx, dy):
                            action("input-send-event", {"events": [
                                {"type": "rel", "data": {"axis": "x", "value": dx}},
                                {"type": "rel", "data": {"axis": "y", "value": dy}}]})
                            time.sleep(0.15)

                        def click():
                            for down in (True, False):
                                action("input-send-event", {"events": [
                                    {"type": "btn", "data": {"button": "left", "down": down}}]})
                                time.sleep(0.1)

                        def key(name):
                            action("send-key", {"keys": [{"type": "qcode", "data": name}], "hold-time": 80})

                        action("qmp_capabilities", {})
                        for dx, dy in ((-100, -70), (-100, -70), (-96, -28)):
                            move(dx, dy)
                        for index, application in enumerate((b"FILE MANAGER", b"SETTINGS", b"EDITOR")):
                            if index:
                                move(0, 54)
                            click()
                            wait_for(b"AETHER " + application + b" READY")
                            if application == b"EDITOR":
                                key("tab")
                                time.sleep(0.15)
                            key("q")
                            wait_for(b"AETHER " + application + b" CLOSED")
                source = "GPT system disk" if args.system_disk else "development volume"
                print(f"UEFI: Files, Settings and Editor launched and closed from the {source}")
            finally:
                process.terminate()
                try:
                    process.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


if __name__ == "__main__":
    main()
