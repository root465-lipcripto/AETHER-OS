#!/usr/bin/env python3
"""Check stable boot failure records with disposable QEMU images."""
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build/boot-failures"
QEMU = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
CPU = os.environ.get("AETHER_QEMU_CPU", "qemu64")
CODE = os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd")
VARS = os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd")
KERNEL_HEADER_SIZE = struct.calcsize("<QIIIIQQQII")
if KERNEL_HEADER_SIZE != 56:
    raise RuntimeError("unexpected AETHER kernel image header size")
KERNEL_HEADER_FIELDS = (
    ("magic", 0),
    ("version", 8),
    ("header-size", 12),
    ("architecture", 16),
    ("flags", 20),
    ("file-size", 24),
    ("memory-size", 32),
    ("entry-offset", 40),
    ("reserved", 52),
)


def observe(work, name, image, code, uefi=False, cpu=None):
    debug = work / (name + ".debug")
    serial = work / (name + ".serial")
    debug.touch()
    command = [QEMU, "-machine", "q35" if uefi else "pc", "-cpu", cpu or CPU,
               "-m", "256M", "-display", "none", "-serial", "stdio", "-monitor", "none",
               "-debugcon", f"file:{debug}", "-global", "isa-debugcon.iobase=0xe9",
               "-no-reboot", "-no-shutdown"]
    if uefi:
        variable = work / (name + ".vars")
        variable.write_bytes(Path(VARS).read_bytes())
        command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={CODE}",
                    "-drive", f"if=pflash,unit=1,format=raw,file={variable}"]
    command += ["-drive", f"if=ide,format=raw,file={image}"]
    with serial.open("wb") as log:
        process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 15
            expected = f"AETHER BOOT ERROR code=0x{code:02x}".encode()
            while time.monotonic() < deadline and process.poll() is None:
                if expected in debug.read_bytes():
                    if b"AETHER OS BOOT OK" in serial.read_bytes():
                        raise AssertionError(f"{name}: entered kernel after failure")
                    print(f"{name}: {expected.decode()}", flush=True)
                    return
                time.sleep(0.05)
            raise AssertionError(f"{name}: missing {expected!r}; debug={debug.read_bytes()[-1000:]!r}, "
                                 f"serial={serial.read_bytes()[-1000:]!r}")
        finally:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def observe_boot(work, name, image):
    debug = work / (name + ".debug")
    serial = work / (name + ".serial")
    debug.touch()
    variable = work / (name + ".vars")
    variable.write_bytes(Path(VARS).read_bytes())
    command = [QEMU, "-machine", "q35", "-cpu", CPU, "-m", "256M", "-display", "none",
               "-serial", "stdio", "-monitor", "none", "-debugcon", f"file:{debug}",
               "-global", "isa-debugcon.iobase=0xe9", "-no-reboot", "-no-shutdown",
               "-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={CODE}",
               "-drive", f"if=pflash,unit=1,format=raw,file={variable}",
               "-drive", f"if=ide,format=raw,file={image}"]
    with serial.open("wb") as log:
        process = subprocess.Popen(command, stdout=log, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline and process.poll() is None:
                if b"AETHER OS BOOT OK" in serial.read_bytes():
                    if b"AETHER TEST injected one stale map key" not in debug.read_bytes():
                        raise AssertionError(f"{name}: injected ExitBootServices retry was not observed")
                    print(f"{name}: injected stale map key retried and kernel booted", flush=True)
                    return
                time.sleep(0.05)
            raise AssertionError(f"{name}: kernel did not boot; debug={debug.read_bytes()[-1000:]!r}, "
                                 f"serial={serial.read_bytes()[-1000:]!r}")
        finally:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def main():
    BUILD.mkdir(parents=True, exist_ok=True)
    subprocess.run([ROOT / "scripts/build-uefi.sh"], check=True,
                   env=dict(os.environ, AETHER_BUILD_DIR=str(BUILD)), stdout=subprocess.DEVNULL)
    header = int((BUILD / "kernel-layout.txt").read_text().split()[0])
    payload = int((BUILD / "kernel-payload-offset.txt").read_text())
    kernel = (BUILD / "kernel.bin").read_bytes()
    with tempfile.TemporaryDirectory(dir=BUILD) as tmp:
        work = Path(tmp)
        original = (BUILD / "AETHER.img").read_bytes()
        bios_disk = work / "bios-malformed.img"
        bios_cases = [(name, header + field_offset, 3)
                      for name, field_offset in KERNEL_HEADER_FIELDS]
        bios_cases.append(("checksum", header + 48, 4))
        for name, offset, code in bios_cases:
            data = bytearray(original)
            data[512 + payload + offset] ^= 0xff
            bios_disk.write_bytes(data)
            observe(work, "bios-" + name, bios_disk, code)
        truncated = work / "bios-disk.img"
        truncated.write_bytes(original[:512])
        observe(work, "bios-disk", truncated, 1)
        observe(work, "bios-cpu", BUILD / "AETHER.img", 2, cpu="qemu64,-lm")
        uefi_disk = work / "uefi-malformed.img"
        base_uefi = (BUILD / "AETHER-UEFI.img").read_bytes()
        cases = [(name, header + field_offset, 3)
                 for name, field_offset in KERNEL_HEADER_FIELDS]
        cases.append(("checksum", header + 48, 4))
        for name, offset, code in cases:
            uefi_disk.write_bytes(base_uefi)
            source = work / "kernel.bin"
            data = bytearray(kernel)
            data[offset] ^= 0xff
            source.write_bytes(data)
            subprocess.run(["mcopy", "-o", "-i", uefi_disk, source, "::/AETHER/KERNEL.BIN"], check=True)
            observe(work, "uefi-" + name, uefi_disk, code, uefi=True)
        uefi_disk.write_bytes(base_uefi)
        source = work / "short-header.bin"
        source.write_bytes(kernel[:header + KERNEL_HEADER_SIZE - 1])
        subprocess.run(["mcopy", "-o", "-i", uefi_disk, source, "::/AETHER/KERNEL.BIN"], check=True)
        observe(work, "uefi-short-header", uefi_disk, 3, uefi=True)
        uefi_disk.write_bytes(base_uefi)
        source = work / "empty.bin"
        source.touch()
        subprocess.run(["mcopy", "-o", "-i", uefi_disk, source, "::/AETHER/KERNEL.BIN"], check=True)
        observe(work, "uefi-empty", uefi_disk, 3, uefi=True)
        subprocess.run(["mdel", "-i", uefi_disk, "::/AETHER/KERNEL.BIN"], check=True)
        observe(work, "uefi-missing", uefi_disk, 8, uefi=True)

        injected_build = work / "injected-build"
        injected_image = work / "uefi-injected.img"
        for mode, name, expected in (
            (1, "uefi-allocate-pages", 5),
            (2, "uefi-get-memory-map", 6),
            (3, "uefi-allocate-pool", 5),
            (5, "uefi-exit-repeated", 7),
            (6, "uefi-boot-info-pages", 5),
        ):
            subprocess.run([ROOT / "scripts/build-uefi.sh"], check=True, stdout=subprocess.DEVNULL,
                           env=dict(os.environ, AETHER_BUILD_DIR=str(injected_build),
                                    AETHER_UEFI_TEST_INJECT=str(mode)))
            injected_image.write_bytes((injected_build / "AETHER-UEFI.img").read_bytes())
            observe(work, name, injected_image, expected, uefi=True)

        subprocess.run([ROOT / "scripts/build-uefi.sh"], check=True, stdout=subprocess.DEVNULL,
                       env=dict(os.environ, AETHER_BUILD_DIR=str(injected_build),
                                AETHER_UEFI_TEST_INJECT="4"))
        injected_image.write_bytes((injected_build / "AETHER-UEFI.img").read_bytes())
        observe_boot(work, "uefi-exit-retry", injected_image)


if __name__ == "__main__":
    main()
