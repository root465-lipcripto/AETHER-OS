#!/usr/bin/env python3
"""Exercise legacy, transitional and modern VirtIO block devices with AFS."""
import os
from pathlib import Path
import selectors
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs


def boot(command, expected_transport, expected_marker):
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as process:
        output = bytearray()
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(process.stdout, selectors.EVENT_READ)
                deadline = time.monotonic() + 35
                while time.monotonic() < deadline:
                    for key, _ in selector.select(min(1, max(0, deadline-time.monotonic()))):
                        part = os.read(key.fd, 4096)
                        if not part:
                            raise RuntimeError(f"QEMU exited: {output[-3000:]!r}")
                        output.extend(part)
                    if b"AETHER VIRTIO AFS FAILED" in output:
                        raise AssertionError(output[-3000:])
                    if expected_marker in output:
                        if expected_transport not in output:
                            raise AssertionError(f"Wrong transport: {output[-3000:]!r}")
                        return b"VirtIO block MMIO: above 4 GiB" in output
                raise TimeoutError(f"Boot did not reach {expected_marker!r}: {output[-3000:]!r}")
        finally:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def main():
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    code = os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd")
    variables = os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd")
    high_seen = False
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="virtio-pci-") as tmp:
        work = Path(tmp)
        probe = work / "init.aex"
        subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests/virtio_afs_probe.c",
                        probe, "virtio-afs-probe"], check=True, stdout=subprocess.DEVNULL)
        for firmware in ("bios", "uefi"):
            for interface, option, transport in (
                    ("legacy", "disable-modern=on", b"PCI legacy"),
                    ("transitional", "disable-legacy=off", b"PCI modern"),
                    ("modern", "disable-legacy=on", b"PCI modern")):
                disk = work / f"{firmware}-{interface}.raw"
                afs.format_image(disk, 1024 * 1024)
                afs.put_file(disk, "init.aex", probe)
                command = [qemu, "-machine", "pc" if firmware == "bios" else "q35",
                           "-cpu", os.environ.get("AETHER_QEMU_CPU", "qemu64"), "-m", "256M",
                           "-display", "none", "-serial", "stdio", "-monitor", "none",
                           "-no-reboot", "-no-shutdown"]
                if firmware == "bios":
                    command += ["-drive", f"format=raw,file={ROOT/'build/AETHER.img'},if=ide"]
                else:
                    vars_file = work / f"{interface}-vars.fd"
                    shutil.copyfile(variables, vars_file)
                    command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                                "-drive", f"if=pflash,unit=1,format=raw,file={vars_file}",
                                "-drive", f"format=raw,snapshot=on,file={ROOT/'build/AETHER-UEFI.img'},if=ide"]
                command += ["-drive", f"if=none,id=afs0,format=raw,file={disk}",
                            "-device", f"virtio-blk-pci,drive=afs0,{option}"]
                high_seen |= boot(command, b"VirtIO block transport: " + transport, b"AETHER VIRTIO AFS CREATED")
                afs.inspect_image(disk)
                boot(command, b"VirtIO block transport: " + transport, b"AETHER VIRTIO AFS PERSISTED")
                afs.inspect_image(disk)
                print(f"{firmware}: {interface} transport, AFS write and reboot persistence passed", flush=True)
        if os.environ.get("AETHER_REQUIRE_HIGH_MMIO") == "1" and not high_seen:
            raise AssertionError("No device used MMIO above 4 GiB")
        print(f"PCI MMIO above 4 GiB exercised: {'yes' if high_seen else 'no'}", flush=True)


if __name__ == "__main__":
    main()
