#!/usr/bin/env python3
"""Exercise delegated reboot and poweroff on disposable AFS disks."""
from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
sys.path.insert(0, str(ROOT / "tools"))
import afs

QEMU = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
CODE = Path(os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd"))
VARS = Path(os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd"))


def connect(path: Path, process: subprocess.Popen[bytes]) -> socket.socket:
    deadline = time.monotonic() + 15
    while time.monotonic() < deadline and process.poll() is None:
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        try:
            sock.connect(str(path))
            sock.settimeout(0.25)
            return sock
        except (FileNotFoundError, ConnectionRefusedError):
            sock.close()
            time.sleep(0.05)
    raise TimeoutError(f"QEMU socket did not appear: {path}")


def send_keys(stream, reply, text: str) -> None:
    qcodes = {" ": "spc", ".": "dot"}
    for character in text:
        name = qcodes.get(character, character)
        request = json.dumps({"execute": "send-key", "arguments": {
            "keys": [{"type": "qcode", "data": name}], "hold-time": 80
        }}).encode() + b"\r\n"
        stream.write(request)
        if "return" not in reply():
            raise RuntimeError(f"QMP rejected key {name}")
        time.sleep(0.12)
    request = b'{"execute":"send-key","arguments":{"keys":[{"type":"qcode","data":"ret"}],"hold-time":80}}\r\n'
    stream.write(request)
    if "return" not in reply():
        raise RuntimeError("QMP rejected Return")


def exercise(work: Path, firmware: str, operation: str, disk: Path) -> None:
    label = f"{firmware}-{operation}"
    serial_path, qmp_path = work / f"{label}.serial", work / f"{label}.qmp"
    log_path = work / f"{label}.qemu.log"
    command = [QEMU, "-machine", "pc" if firmware == "BIOS" else "q35",
               "-cpu", os.environ.get("AETHER_QEMU_CPU", "qemu64"), "-m", "256M",
               "-display", "none", "-chardev",
               f"socket,id=ser,path={serial_path},server=on,wait=on", "-serial", "chardev:ser",
               "-qmp", f"unix:{qmp_path},server=on,wait=off", "-monitor", "none", "-no-reboot"]
    if firmware == "BIOS":
        command += ["-drive", f"format=raw,file={BUILD / 'AETHER.img'},if=ide"]
        device = "disable-modern=on"
    else:
        var_path = work / "OVMF_VARS.fd"
        shutil.copyfile(VARS, var_path)
        command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={CODE}",
                    "-drive", f"if=pflash,unit=1,format=raw,file={var_path}",
                    "-drive", f"format=raw,snapshot=on,file={BUILD / 'AETHER-UEFI.img'},if=ide"]
        device = "disable-legacy=on"
    command += ["-drive", f"if=none,id=afs,format=raw,file={disk}",
                "-device", f"virtio-blk-pci,drive=afs,{device}"]

    serial = qmp = None
    output = bytearray()
    with log_path.open("wb") as log:
        process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT)
        try:
            serial = connect(serial_path, process)
            qmp = connect(qmp_path, process)
            stream = qmp.makefile("rwb", buffering=0)

            def reply() -> dict:
                while True:
                    line = stream.readline()
                    if not line:
                        raise RuntimeError("QMP closed before replying")
                    message = json.loads(line)
                    if "event" not in message:
                        return message

            if "QMP" not in reply():
                raise RuntimeError("QMP greeting missing")
            stream.write(b'{"execute":"qmp_capabilities"}\r\n')
            if "return" not in reply():
                raise RuntimeError("QMP negotiation failed")

            deadline = time.monotonic() + 45
            while b"aether> " not in output and time.monotonic() < deadline:
                if process.poll() is not None:
                    raise RuntimeError(f"QEMU exited before shell: {process.returncode}")
                serial.settimeout(min(0.3, max(0.01, deadline - time.monotonic())))
                try:
                    output.extend(serial.recv(4096))
                except TimeoutError:
                    pass
            if b"aether> " not in output:
                raise TimeoutError(f"init shell did not start: {output[-3000:]!r}")
            if b"AETHER ACPI MADT" not in output:
                raise AssertionError("ACPI discovery did not precede the init shell")

            send_keys(stream, reply, "run deny.aex")
            deadline = time.monotonic() + 8
            while b"program exited successfully" not in output and time.monotonic() < deadline:
                serial.settimeout(0.25)
                try:
                    part = serial.recv(4096)
                    if part:
                        output.extend(part)
                except TimeoutError:
                    pass
            if b"program exited successfully" not in output:
                raise AssertionError(f"unprivileged power-control denial failed: {output[-3000:]!r}")
            if process.poll() is not None:
                raise AssertionError("unprivileged child reset QEMU")

            send_keys(stream, reply, operation)

            deadline = time.monotonic() + 10
            while process.poll() is None and time.monotonic() < deadline:
                try:
                    serial.settimeout(0.2)
                    part = serial.recv(4096)
                    if part:
                        output.extend(part)
                except TimeoutError:
                    pass
                time.sleep(0.05)
            if process.poll() is None:
                raise AssertionError(f"reboot did not reset/stop QEMU; serial tail={output[-3000:]!r}")
            if b"reboot unavailable" in output:
                raise AssertionError(f"init lacked system-control access: {output[-3000:]!r}")
            if operation == "reboot":
                print(f"{label}: init reboot syscall caused QEMU reset/exit")
            else:
                print(f"{label}: init poweroff syscall caused QEMU shutdown/exit")
        finally:
            if serial is not None:
                serial.close()
            if qmp is not None:
                qmp.close()
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()


def main() -> int:
    with tempfile.TemporaryDirectory(dir=BUILD, prefix="reboot-") as temporary:
        work = Path(temporary)
        obj, code, data, image = (work / name for name in
                                  ("init.o", "init.code", "init.data", "init.aex"))
        subprocess.run(["as", "--64", "-o", obj, ROOT / "examples/init.S"], check=True)
        subprocess.run(["objcopy", "-O", "binary", "--only-section=.text", obj, code], check=True)
        subprocess.run(["objcopy", "-O", "binary", "--only-section=.data", obj, data], check=True)
        subprocess.run([sys.executable, ROOT / "tools/aex.py", "pack", image,
                        "--code", code, "--data", data, "--bss-size", "0",
                        "--stack-pages", "2"], check=True, stdout=subprocess.DEVNULL)
        denied_source = work / "deny.S"
        denied_source.write_text(
            ".code64\n.section .text,\"ax\",@progbits\n.global _start\n"
            "_start:\n movq $65, %rax\n int $0x80\n cmpq $-13, %rax\n"
            " jne fail\n movq $66, %rax\n int $0x80\n cmpq $-13, %rax\n"
            " jne fail\n xorq %rdi, %rdi\n movq $5, %rax\n int $0x80\n"
            "fail:\n movq $1, %rdi\n movq $5, %rax\n int $0x80\n ud2\n"
            ".section .data,\"aw\",@progbits\n.byte 0\n")
        denied_obj, denied_code, denied_data = (work / name for name in
                                                  ("deny.o", "deny.code", "deny.data"))
        denied_image = work / "deny.aex"
        subprocess.run(["as", "--64", "-o", denied_obj, denied_source], check=True)
        subprocess.run(["objcopy", "-O", "binary", "--only-section=.text", denied_obj,
                        denied_code], check=True)
        subprocess.run(["objcopy", "-O", "binary", "--only-section=.data", denied_obj,
                        denied_data], check=True)
        subprocess.run([sys.executable, ROOT / "tools/aex.py", "pack", denied_image,
                        "--code", denied_code, "--data", denied_data, "--bss-size", "0",
                        "--stack-pages", "2"], check=True, stdout=subprocess.DEVNULL)
        disk = work / "root.afs"
        afs.format_image(disk, 1024 * 1024)
        afs.put_file(disk, "init.aex", image)
        afs.put_file(disk, "deny.aex", denied_image)
        for firmware in ("BIOS", "UEFI"):
            for operation in ("reboot", "poweroff"):
                exercise(work, firmware, operation, disk)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
