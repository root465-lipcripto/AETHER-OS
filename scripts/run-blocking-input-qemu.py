#!/usr/bin/env python3
from __future__ import annotations

import os
import socket
import subprocess
import sys
import time
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 5:
        raise SystemExit("usage: run-blocking-input-qemu.py QEMU BIOS_IMAGE AFS_IMAGE LOG")
    qemu, bios_image, afs_image, log_path = sys.argv[1:]
    log = Path(log_path)
    socket_path = str(log.with_suffix(".sock"))
    try:
        os.unlink(socket_path)
    except FileNotFoundError:
        pass

    command = [
        qemu,
        "-machine", "pc",
        "-cpu", "qemu64",
        "-m", "256M",
        "-drive", f"format=raw,file={bios_image},if=ide",
        "-drive", f"if=none,id=afs0,format=raw,file={afs_image}",
        "-device", "virtio-blk-pci,drive=afs0,disable-modern=on",
        "-display", "none",
        "-chardev", f"socket,id=serial0,path={socket_path},server=on,wait=on",
        "-serial", "chardev:serial0",
        "-monitor", "none",
        "-no-reboot",
        "-no-shutdown",
    ]

    output = bytearray()
    process = None
    serial = None
    try:
        with log.open("wb") as logfile:
            process = subprocess.Popen(command, stdout=logfile, stderr=subprocess.STDOUT)
            deadline = time.monotonic() + 10.0
            while serial is None:
                if process.poll() is not None:
                    raise RuntimeError(f"QEMU exited before serial connected: {process.returncode}")
                if time.monotonic() >= deadline:
                    raise TimeoutError("timed out connecting to QEMU serial socket")
                client = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                try:
                    client.connect(socket_path)
                    serial = client
                except (FileNotFoundError, ConnectionRefusedError):
                    client.close()
                    time.sleep(0.05)
            serial.settimeout(0.2)

            def wait_for(marker: bytes, timeout: float) -> None:
                deadline = time.monotonic() + timeout
                while marker not in output:
                    if process.poll() is not None:
                        raise RuntimeError(f"QEMU exited before marker {marker!r}: {process.returncode}")
                    remaining = deadline - time.monotonic()
                    if remaining <= 0:
                        raise TimeoutError(f"timed out waiting for serial marker {marker!r}")
                    serial.settimeout(min(0.2, remaining))
                    try:
                        data = serial.recv(4096)
                    except TimeoutError:
                        continue
                    if not data:
                        raise RuntimeError("QEMU closed its serial socket")
                    output.extend(data)
                    logfile.write(data)
                    logfile.flush()

            wait_for(b"AETHER TEST INPUT TASK BLOCKED", 15.0)
            wait_for(b"AETHER INPUT CHILD RAN", 10.0)
            wait_for(b"AETHER TEST KERNEL IDLE", 10.0)
            serial.sendall(b"x\n")
            wait_for(b"AETHER INPUT SCHEDULER PASS", 10.0)
            wait_for(b"AETHER AFS user session ended", 5.0)
            if os.environ.get("AETHER_EXPECT_IOAPIC") and b"AETHER external interrupts: I/O APIC" not in output:
                raise RuntimeError("I/O APIC was not selected")
            if os.environ.get("AETHER_EXPECT_PIC") and b"AETHER external interrupts: PIC fallback" not in output:
                raise RuntimeError("PIC fallback was not selected")

            block_at = output.index(b"AETHER TEST INPUT TASK BLOCKED")
            child_at = output.index(b"AETHER INPUT CHILD RAN")
            idle_at = output.index(b"AETHER TEST KERNEL IDLE")
            parent_at = output.index(b"AETHER INPUT SCHEDULER PASS")
            end_at = output.index(b"AETHER AFS user session ended")
            if not block_at < child_at < idle_at < parent_at < end_at:
                raise RuntimeError("serial events did not prove blocked-task scheduling order")
            if b"AETHER UART IRQ4 bytes=2" not in output:
                raise RuntimeError("QEMU did not deliver the two test bytes through UART IRQ4")
    except Exception as error:
        print(f"blocking-input QEMU test failed: {error}", file=sys.stderr)
        if output:
            print(output.decode("latin-1", errors="replace"), file=sys.stderr)
        elif log.exists():
            print(log.read_text(errors="replace"), file=sys.stderr)
        return 1
    finally:
        if serial is not None:
            serial.close()
        if process is not None and process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=2.0)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        try:
            os.unlink(socket_path)
        except FileNotFoundError:
            pass

    print(f"Blocked input scheduling passed; serial log: {log}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
