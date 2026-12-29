#!/usr/bin/env python3
"""Check CPU identification and baseline policy on BIOS and UEFI."""
import os
from pathlib import Path
import re
import selectors
import shutil
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]


def run(work, firmware, model, vendor, family=None):
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    command = [qemu, "-machine", "pc" if firmware == "BIOS" else "q35",
               "-cpu", model, "-smp", "4,sockets=1,cores=2,threads=2", "-m", "256M",
               "-display", "none", "-serial", "stdio", "-monitor", "none",
               "-no-reboot", "-no-shutdown"]
    if firmware == "UEFI":
        code = os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd")
        variables = os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd")
        dest = work / "vars.fd"
        shutil.copyfile(variables, dest)
        command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                    "-drive", f"if=pflash,unit=1,format=raw,file={dest}"]
    image = ROOT / "build" / ("AETHER.img" if firmware == "BIOS" else "AETHER-UEFI.img")
    command += ["-drive", f"format=raw,snapshot=on,file={image},if=ide"]
    process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT)
    output = bytearray()
    try:
        with selectors.DefaultSelector() as selector:
            selector.register(process.stdout, selectors.EVENT_READ)
            deadline = time.monotonic() + 45
            while time.monotonic() < deadline and process.poll() is None:
                if not selector.select(0.5):
                    continue
                chunk = os.read(process.stdout.fileno(), 4096)
                if not chunk:
                    break
                output.extend(chunk)
                if vendor is None and b"AETHER CPU baseline unsupported" in output:
                    assert b"AETHER OS BOOT OK" not in output
                    print(f"{firmware} {model}: unsupported baseline rejected")
                    return
                if vendor is not None and f"CPU vendor: {vendor}".encode() in output:
                    match = re.search(rb"AETHER CPU family=(\d+) model=(\d+) stepping=(\d+) features=([0-9a-fA-F]+) physical-bits=(\d+) virtual-bits=(\d+)", output)
                    topo = re.search(rb"AETHER CPU topology=(amd|extended|legacy) apic=(\d+) threads-per-core=(\d+) logical-per-package=(\d+)", output)
                    assert match and topo and b"AETHER OS BOOT OK" in output
                    assert f"CPU vendor: {vendor}".encode() in output
                    assert int(match[1]) == family and int(match[4], 16) & 0x87f == 0x87f
                    if topo[1] != b"legacy":
                        assert int(topo[3]) == 2 and int(topo[4]) == 4, topo.group()
                    print(f"{firmware} {model}: {match.group().decode()} {topo.group().decode()}")
                    return
        raise AssertionError(f"{firmware} {model}: {output[-3000:]!r}")
    finally:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        process.stdout.close()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="aether-cpu-", dir=ROOT / "build") as temp:
        for firmware in ("BIOS", "UEFI"):
            for model in ("EPYC-v1", "EPYC-v2", "EPYC-v3", "EPYC-v4"):
                run(Path(temp), firmware, model, "AuthenticAMD", 23)
            run(Path(temp), firmware, "EPYC-Genoa-v1", "AuthenticAMD", 25)
            run(Path(temp), firmware, "Nehalem", "GenuineIntel", 6)
        run(Path(temp), "BIOS", "qemu64,-nx", None)
