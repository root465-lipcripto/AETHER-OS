#!/usr/bin/env python3
"""Exercise an actual VirtIO RX interrupt and a blocked ring-3 task."""
import os
from pathlib import Path
import selectors
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs


def run(firmware, cpus, mode, disk, work, build, recovered=False, expected_msix=None):
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    code = os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd")
    vars_source = os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd")
    mac = bytes.fromhex("525400123456")
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        listener.settimeout(10)
        port = listener.getsockname()[1]
        command = [qemu, "-machine", "pc" if firmware == "bios" else "q35",
                   "-cpu", os.environ.get("AETHER_QEMU_CPU", "qemu64"),
                   "-smp", str(cpus), "-m", "256M", "-display", "none",
                   "-serial", "stdio", "-monitor", "none", "-no-reboot", "-no-shutdown"]
        if firmware == "bios":
            command += ["-drive", f"format=raw,file={build/'AETHER.img'},if=ide"]
        else:
            var = work / "vars.fd"
            shutil.copyfile(vars_source, var)
            command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                        "-drive", f"if=pflash,unit=1,format=raw,file={var}",
                        "-drive", f"format=raw,snapshot=on,file={build/'AETHER-UEFI.img'},if=ide"]
        option = {"modern": "disable-legacy=on", "transitional": "disable-legacy=off",
                  "no-msix": "disable-legacy=on,vectors=0", "legacy": "disable-modern=on"}[mode]
        command += ["-drive", f"if=none,id=afs,format=raw,snapshot=on,file={disk}",
                    "-device", "virtio-blk-pci,drive=afs,disable-modern=on",
                    "-netdev", f"socket,id=net,connect=127.0.0.1:{port}",
                    "-device", f"virtio-net-pci,netdev=net,{option},mac={mac.hex(':')}"]
        with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as proc:
            try:
                connection, _ = listener.accept()
                with connection, selectors.DefaultSelector() as selector:
                    selector.register(proc.stdout, selectors.EVENT_READ)
                    output = bytearray()
                    sent = False
                    deadline = time.monotonic() + 30
                    while time.monotonic() < deadline:
                        for key, _ in selector.select(0.2):
                            chunk = os.read(key.fd, 4096)
                            if not chunk:
                                raise RuntimeError(f"QEMU exited: {output[-3000:]!r}")
                            output.extend(chunk)
                        if not sent and b"AETHER NET WAIT ARMED" in output:
                            # Let the task enter its blocking syscall before injection.
                            time.sleep(0.15)
                            frame = mac + bytes.fromhex("020000000001") + b"\x88\xb5IRQ" + bytes(43)
                            assert len(frame) == 60
                            connection.sendall(struct.pack("!I", len(frame)) + frame)
                            sent = True
                        if b"AETHER NET WAIT PASS" in output:
                            msix = mode in ("modern", "transitional")
                            if expected_msix is not None:
                                msix = expected_msix
                            if expected_msix is False and b"AETHER VIRTIO NET FALLBACK PASS" not in output:
                                raise AssertionError("Vector rejection was not observed")
                            if recovered and b"AETHER VIRTIO NET RECOVERY PASS" not in output:
                                raise AssertionError("Recovery was not observed")
                            if msix and b"AETHER VirtIO network MSI-X RX observed" not in output:
                                raise AssertionError(f"No MSI-X RX interrupt: {output[-3000:]!r}")
                            if msix and b"AETHER NET WAIT IRQ WAKE" not in output:
                                raise AssertionError(f"Task did not wake from IRQ: {output[-3000:]!r}")
                            if not msix and b"AETHER VirtIO network MSI-X RX observed" in output:
                                raise AssertionError("Polling device unexpectedly used MSI-X")
                            if not msix and b"AETHER NET WAIT POLL WAKE" not in output:
                                raise AssertionError("Polling fallback did not receive the frame")
                            return
                    raise TimeoutError(f"Network wait failed: {output[-3000:]!r}")
            finally:
                proc.terminate()
                try:
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()


def main():
    subprocess.run(["make", "uefi-build"], cwd=ROOT, check=True, stdout=subprocess.DEVNULL)
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="msix-") as tmp:
        work = Path(tmp)
        app = work / "init.aex"
        subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests/net_irq_wait.c",
                        app, "net-irq-wait"], check=True, stdout=subprocess.DEVNULL)
        disk = work / "afs.raw"
        afs.format_image(disk, 1024 * 1024)
        afs.put_file(disk, "init.aex", app)
        for firmware in ("bios", "uefi"):
            for cpus in (1, 4):
                for mode in ("modern", "transitional", "no-msix", "legacy"):
                    run(firmware, cpus, mode, disk, work, ROOT / "build")
                    print(f"{firmware} {cpus} CPU: {mode} wait passed", flush=True)
        recovery_build = ROOT / "build/msix-recovery"
        env = dict(os.environ, AETHER_BUILD_DIR=str(recovery_build), AETHER_TEST_VIRTIO_NET="3")
        subprocess.run([ROOT / "scripts/build-uefi.sh"], env=env, check=True,
                       stdout=subprocess.DEVNULL)
        for firmware in ("bios", "uefi"):
            run(firmware, 4, "modern", disk, work, recovery_build, recovered=True)
            print(f"{firmware} 4 CPUs: MSI-X after reset passed", flush=True)
        fallback_build = ROOT / "build/msix-fallback"
        env = dict(os.environ, AETHER_BUILD_DIR=str(fallback_build), AETHER_TEST_VIRTIO_NET="4")
        subprocess.run([ROOT / "scripts/build-uefi.sh"], env=env, check=True,
                       stdout=subprocess.DEVNULL)
        for firmware in ("bios", "uefi"):
            run(firmware, 4, "modern", disk, work, fallback_build, expected_msix=False)
            print(f"{firmware} 4 CPUs: rejected MSI-X assignment fallback passed", flush=True)


if __name__ == "__main__":
    main()
