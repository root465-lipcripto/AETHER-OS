#!/usr/bin/env python3
"""Exercise remote kernel-page remapping on each online CPU."""
import os
from pathlib import Path
import runpy
import selectors
import shutil
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build" / "tlb-test"
make_disk = runpy.run_path(str(ROOT / "scripts/test-smp-qemu.py"))["make_test_disk"]


def run(work, firmware, cpus):
    command = [os.environ.get("AETHER_QEMU", "qemu-system-x86_64"),
               "-machine", "pc" if firmware == "BIOS" else "q35",
               "-cpu", os.environ.get("AETHER_QEMU_CPU", "qemu64"),
               "-smp", str(cpus), "-m", "256M", "-display", "none",
               "-serial", "stdio", "-monitor", "none", "-no-reboot", "-no-shutdown"]
    if firmware == "UEFI":
        code = os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd")
        variables = os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd")
        copy = work / "vars.fd"
        shutil.copyfile(variables, copy)
        command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                    "-drive", f"if=pflash,unit=1,format=raw,file={copy}"]
    image = BUILD / ("AETHER.img" if firmware == "BIOS" else "AETHER-UEFI.img")
    command += ["-drive", f"format=raw,snapshot=on,file={image},if=ide",
                "-drive", f"if=none,id=afs0,format=raw,snapshot=on,file={work / 'afs.raw'}",
                "-device", "virtio-blk-pci,drive=afs0,disable-modern=on"]
    with (work / "qemu.stderr").open("wb") as errors:
        proc = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                stderr=errors)
        output = bytearray()
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(proc.stdout, selectors.EVENT_READ)
                deadline = time.monotonic() + 90
                while time.monotonic() < deadline and proc.poll() is None:
                    if not selector.select(0.5):
                        continue
                    chunk = os.read(proc.stdout.fileno(), 4096)
                    if not chunk:
                        break
                    output.extend(chunk)
                    if b"AETHER TLB SELFTEST FAILED" in output:
                        break
                    if b"CPU vendor: " in output:
                        break
            marker = f"AETHER TLB remote remap verified cpus={cpus}".encode()
            if marker not in output or b"AETHER AFS user session ended" not in output:
                raise AssertionError(f"{firmware}/{cpus}: {output[-3500:]!r}; "
                                     f"QEMU: {(work / 'qemu.stderr').read_text()}")
            print(f"{firmware}: remote page remap verified on {cpus} CPUs", flush=True)
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
            proc.stdout.close()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir=BUILD, prefix="run-") as directory:
        work = Path(directory)
        make_disk(work)
        for firmware in ("BIOS", "UEFI"):
            for cpus in (2, 4, 8):
                run(work, firmware, cpus)
