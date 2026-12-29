#!/usr/bin/env python3
"""Verify firmware ACPI discovery on both boot paths with four virtual CPUs."""
import os
from pathlib import Path
import re
import selectors
import shutil
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]

def run(firmware, work):
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    cpu = os.environ.get("AETHER_QEMU_CPU", "qemu64")
    command = [qemu, "-machine", "pc" if firmware == "BIOS" else "q35",
               "-cpu", cpu, "-smp", "4", "-m", "256M", "-display", "none",
               "-serial", "stdio", "-monitor", "none", "-no-reboot", "-no-shutdown"]
    if firmware == "UEFI":
        code = os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd")
        variables = os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd")
        dest = work / "vars.fd"
        shutil.copyfile(variables, dest)
        command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                    "-drive", f"if=pflash,unit=1,format=raw,file={dest}"]
    image = ROOT / "build" / ("AETHER.img" if firmware == "BIOS" else "AETHER-UEFI.img")
    command += ["-drive", f"format=raw,snapshot=on,file={image},if=ide"]
    proc = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT)
    output = bytearray()
    try:
        with selectors.DefaultSelector() as selector:
            selector.register(proc.stdout, selectors.EVENT_READ)
            deadline = time.monotonic() + 40
            while time.monotonic() < deadline and proc.poll() is None:
                if not selector.select(0.5):
                    continue
                chunk = os.read(proc.stdout.fileno(), 4096)
                if not chunk:
                    break
                output.extend(chunk)
                match = re.search(rb"AETHER ACPI MADT CPUs=(\d+) IOAPICs=(\d+) overrides=(\d+) LAPIC=([0-9a-fA-F]{16}) RESET=([0-9a-fA-F]{4}/[0-9a-fA-F]{2}|8042-fallback) S5=([0-9a-fA-F]{2}/[0-9a-fA-F]{2}|unavailable)(?: PM1=([0-9a-fA-F]{4}/[0-9a-fA-F]{4})| DSDT=([0-9a-fA-F]{16}) PM1=([0-9a-fA-F]{4}/[0-9a-fA-F]{4}))?\r?\n", output)
                if match:
                    cpus, ioapics, overrides = map(int, match.group(1, 2, 3))
                    assert cpus == 4 and ioapics >= 1 and overrides >= 1, match.group()
                    assert int(match.group(4), 16) != 0
                    reset = match.group(5).decode()
                    if firmware == "UEFI":
                        port, value = reset.split("/")
                        assert int(port, 16) == 0x0cf9 and int(value, 16) != 0, match.group()
                    else:
                        assert reset == "8042-fallback" or (
                            reset.lower().startswith("0cf9/") and
                            int(reset.split("/")[1], 16) != 0), match.group()
                    s5 = match.group(6).decode()
                    pm1 = match.group(7) or match.group(9)
                    if firmware == "UEFI":
                        assert s5 != "unavailable" and pm1, match.group()
                    elif s5 != "unavailable":
                        assert pm1, match.group()
                        assert all(int(value, 16) <= 7 for value in s5.split("/")), match.group()
                    print(f"{firmware}: {match.group().decode()}")
                    return
                if b"AETHER ACPI topology unavailable or invalid" in output:
                    break
        raise AssertionError(f"{firmware} ACPI discovery failed: {output[-3000:]!r}")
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
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="acpi-") as temp:
        for firmware in ("BIOS", "UEFI"):
            run(firmware, Path(temp))
