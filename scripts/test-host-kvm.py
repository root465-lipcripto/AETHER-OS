#!/usr/bin/env python3
"""Boot BIOS and UEFI images through KVM using the current AMD host CPU."""
from __future__ import annotations

import os
from pathlib import Path
import re
import selectors
import shutil
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build" / "host-kvm"
BOOT_MARKER = re.compile(
    rb"AETHER SMP online=4 attempted=3 failed=0 unsupported=0 "
    rb"work_verified=3 work_failed=0"
)
CPU_MARKER = re.compile(
    rb"AETHER CPU family=(\d+) model=(\d+) stepping=(\d+) "
    rb"features=([0-9a-fA-F]+) physical-bits=(\d+) virtual-bits=(\d+)"
)
AMD_TOPOLOGY_MARKER = re.compile(
    rb"AETHER CPU topology=amd apic=\d+ threads-per-core=2 "
    rb"logical-per-package=4 node=\d+ nodes-per-package=1"
)


def boot_complete(output: bytearray, firmware: str) -> bool:
    if not BOOT_MARKER.search(output) or not AMD_TOPOLOGY_MARKER.search(output):
        return False
    if b"AETHER OS BOOT OK" not in output or b"CPU vendor: AuthenticAMD" not in output:
        return False
    return firmware != "UEFI" or b"AETHER GOP boot console rendered" in output


def host_cpu() -> dict[str, str]:
    fields: dict[str, str] = {}
    for line in Path("/proc/cpuinfo").read_text().splitlines():
        if ":" not in line:
            continue
        key, value = (part.strip() for part in line.split(":", 1))
        if key in {"vendor_id", "model name", "cpu family", "model", "stepping"}:
            fields.setdefault(key, value)
    if fields.get("vendor_id") != "AuthenticAMD":
        raise RuntimeError(f"host KVM test requires AMD; found {fields.get('vendor_id', 'unknown')}")
    if not Path("/dev/kvm").exists() or not os.access("/dev/kvm", os.R_OK | os.W_OK):
        raise RuntimeError("/dev/kvm is not accessible for read/write")
    return fields


def run_firmware(host: dict[str, str], firmware: str) -> None:
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    image_name = "AETHER.img" if firmware == "BIOS" else "AETHER-UEFI.img"
    image = ROOT / "build" / image_name
    if not image.is_file():
        raise RuntimeError(f"missing {image}; build AETHER before this test")
    command = [qemu, "-machine", "pc" if firmware == "BIOS" else "q35",
               "-accel", "kvm", "-cpu", "host,+topoext",
               "-smp", "4,sockets=1,cores=2,threads=2", "-m", "256M",
               "-display", "none", "-serial", "stdio", "-monitor", "none",
               "-no-reboot", "-no-shutdown"]
    if firmware == "UEFI":
        code = Path(os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd"))
        variables = Path(os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd"))
        if not code.is_file() or not variables.is_file():
            raise RuntimeError("OVMF code/variables missing; set AETHER_OVMF_CODE and AETHER_OVMF_VARS")
        vars_copy = BUILD / "OVMF_VARS.fd"
        shutil.copyfile(variables, vars_copy)
        command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                    "-drive", f"if=pflash,unit=1,format=raw,file={vars_copy}"]
    command += ["-drive", f"format=raw,snapshot=on,file={image},if=ide"]
    process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT)
    output = bytearray()
    try:
        assert process.stdout is not None
        with selectors.DefaultSelector() as selector:
            selector.register(process.stdout, selectors.EVENT_READ)
            deadline = time.monotonic() + 45
            while time.monotonic() < deadline and process.poll() is None:
                if not selector.select(0.25):
                    continue
                chunk = os.read(process.stdout.fileno(), 4096)
                if not chunk:
                    break
                output.extend(chunk)
                if boot_complete(output, firmware):
                    break
        if not boot_complete(output, firmware):
            raise AssertionError(f"{firmware} KVM boot did not pass four-CPU SMP: {output[-4000:]!r}")
        brand = re.search(rb"AETHER CPU brand=(.+?)\r?$", output, re.MULTILINE)
        cpu = CPU_MARKER.search(output)
        if brand is None or cpu is None:
            raise AssertionError(f"{firmware} KVM boot CPU record missing: {output[-2000:]!r}")
        if brand.group(1).decode().strip() != host["model name"]:
            raise AssertionError(f"KVM CPU brand differs from host: {brand.group(1)!r}")
        reported = tuple(int(cpu[index]) for index in (1, 2, 3))
        expected = tuple(int(host[key]) for key in ("cpu family", "model", "stepping"))
        if reported != expected:
            raise AssertionError(f"KVM guest CPUID {reported} differs from host {expected}")
        features = int(cpu[4], 16)
        if features & 0x87F != 0x87F:
            raise AssertionError(f"KVM guest is missing required x86-64 baseline features: {features:#x}")
        if firmware == "UEFI" and b"AETHER GOP boot console rendered" not in output:
            raise AssertionError("UEFI KVM boot did not render the GOP console")
        print(f"{firmware} KVM host CPU: {brand.group(1).decode().strip()}; "
              f"family={reported[0]} model={reported[1]} stepping={reported[2]}; "
              "AMD TopologyExtensions 2x2 passed; 4 vCPUs online; kernel baseline passed")
    finally:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        if process.stdout is not None:
            process.stdout.close()


def main() -> None:
    BUILD.mkdir(parents=True, exist_ok=True)
    host = host_cpu()
    print(f"AMD KVM host inventory: {host['model name']} family={host['cpu family']} "
          f"model={host['model']} stepping={host['stepping']}")
    for firmware in ("BIOS", "UEFI"):
        run_firmware(host, firmware)


if __name__ == "__main__":
    main()
