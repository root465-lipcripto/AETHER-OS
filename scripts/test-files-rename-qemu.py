#!/usr/bin/env python3
"""Exercise the Files rename dialog on a disposable desktop volume."""
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import runpy

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
read_file = runpy.run_path(str(ROOT / "scripts/test-storage-writes.py"))["read_file"]


def main():
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    code = os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd")
    variables = os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd")
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="files-rename-") as tmp:
        work = Path(tmp)
        disk, log, qmp = work / "desktop.afs", work / "serial.log", work / "qmp"
        shutil.copyfile(ROOT / "build/AETHER-desktop.afs", disk)
        index = afs.inspect_image(disk)["file_count"]
        payload = work / "fixture"
        payload.write_bytes(b"rename dialog payload")
        afs.put_file(disk, "rename-test.txé", payload)
        afs.put_file(disk, "delete-test.txt", payload)
        afs.make_dir(disk, "test-docs")
        afs.make_dir(disk, "test-docs/sub")
        afs.put_file(disk, "test-docs/sub/note.txt", payload)
        shutil.copyfile(variables, work / "vars.fd")
        command = [qemu, "-machine", "q35", "-cpu", os.environ.get("AETHER_QEMU_CPU", "qemu64"),
                   "-m", "256M", "-display", "none", "-monitor", "none",
                   "-serial", f"file:{log}", "-qmp", f"unix:{qmp},server=on,wait=off",
                   "-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                   "-drive", f"if=pflash,unit=1,format=raw,file={work / 'vars.fd'}",
                   "-drive", f"format=raw,snapshot=on,file={ROOT / 'build/AETHER-UEFI.img'},if=ide",
                   "-drive", f"if=none,id=afs,format=raw,file={disk}",
                   "-device", "virtio-blk-pci,drive=afs,disable-modern=on",
                   "-no-reboot", "-no-shutdown"]
        with (work / "errors").open("wb") as errors:
            process = subprocess.Popen(command, stdout=errors, stderr=errors)
            try:
                def wait(marker, count=1):
                    deadline = time.monotonic() + 45
                    while time.monotonic() < deadline and process.poll() is None:
                        output = log.read_bytes() if log.exists() else b""
                        if output.count(marker) >= count:
                            return
                        time.sleep(0.1)
                    raise AssertionError(f"Missing {marker!r}: {output[-3000:]!r}")

                wait(b"AETHER USER COMPOSITOR SERVICE READY")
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

                        assert "QMP" in reply()

                        def action(name, args):
                            stream.write(json.dumps({"execute": name, "arguments": args}).encode() + b"\r\n")
                            response = reply()
                            if "return" not in response:
                                raise RuntimeError(response)

                        def key(name):
                            action("send-key", {"keys": [{"type": "qcode", "data": name}], "hold-time": 80})
                            time.sleep(0.35)

                        action("qmp_capabilities", {})
                        key("f1")
                        wait(b"AETHER FILE MANAGER READY")
                        for _ in range(index):
                            key("j")
                        key("r")
                        wait("AETHER FILE MANAGER RENAME STARTED rename-test.txé".encode())
                        key("ret")
                        wait(b"AETHER FILE MANAGER RENAME FAILED")
                        key("esc")
                        wait(b"AETHER FILE MANAGER RENAME CANCELLED")
                        key("r")
                        wait("AETHER FILE MANAGER RENAME STARTED rename-test.txé".encode(), 2)
                        key("backspace")
                        key("ret")
                        wait(b"AETHER FILE MANAGER RENAMED rename-test.tx")
                        key("ret")
                        wait(b"AETHER FILE MANAGER OPENED rename-test.tx")
                        key("j")
                        key("d")
                        wait(b"AETHER FILE MANAGER DELETE STARTED delete-test.txt")
                        key("esc")
                        wait(b"AETHER FILE MANAGER DELETE CANCELLED")
                        key("d")
                        wait(b"AETHER FILE MANAGER DELETE STARTED delete-test.txt", 2)
                        key("ret")
                        wait(b"AETHER FILE MANAGER DELETED delete-test.txt")
                        key("ret")
                        wait(b"AETHER FILE MANAGER DIRECTORY CHANGED")
                        key("ret")
                        wait(b"AETHER FILE MANAGER DIRECTORY CHANGED", 2)
                        key("ret")
                        wait(b"AETHER FILE MANAGER OPENED note.txt")
                        key("r")
                        wait(b"AETHER FILE MANAGER RENAME STARTED note.txt")
                        key("backspace")
                        key("ret")
                        wait(b"AETHER FILE MANAGER RENAMED note.tx")
                        key("d")
                        wait(b"AETHER FILE MANAGER DELETE STARTED note.tx")
                        key("ret")
                        wait(b"AETHER FILE MANAGER DELETED note.tx")
                        key("backspace")
                        wait(b"AETHER FILE MANAGER DIRECTORY CHANGED", 3)
                        key("backspace")
                        wait(b"AETHER FILE MANAGER DIRECTORY CHANGED", 4)
                        key("q")
                        wait(b"AETHER FILE MANAGER CLOSED")
            finally:
                process.terminate()
                try:
                    process.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait()
        afs.inspect_image(disk)
        with disk.open("rb") as image:
            layout = afs.parse_superblock(afs.read_block(image, 0), disk.stat().st_size, "superblock")
            _, block = afs.resolve_directory(image, layout, [b"test-docs", b"sub"])
            assert int.from_bytes(afs.read_block(image, block)[8:12], "little") == 2
        assert read_file(disk, "rename-test.tx") == payload.read_bytes()
        try:
            read_file(disk, "delete-test.txt")
        except AssertionError:
            pass
        else:
            raise AssertionError("deleted file remains on disk")
        print("Files rename and delete dialogs, cancellation and disk contents passed", flush=True)


if __name__ == "__main__":
    main()
