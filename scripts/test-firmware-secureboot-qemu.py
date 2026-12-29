#!/usr/bin/env python3
"""Verify that OVMF Secure Boot accepts a signed loader and rejects an unsigned one."""
import os
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
OVMF_OWNER = "a0baa8a3-041d-48a8-bc87-c36d121b5e3d"
DENIED = b"Access Denied"
BOOT_OK = b"AETHER OS BOOT OK"


def required_tool(env_name, command):
    value = os.environ.get(env_name) or shutil.which(command)
    if not value:
        raise RuntimeError(f"{command} is required; set {env_name} to its path")
    return value


def required_file(env_name, candidates):
    value = os.environ.get(env_name)
    if value:
        path = Path(value)
        if path.is_file():
            return path
        raise RuntimeError(f"{env_name} does not point to a file: {path}")
    for candidate in candidates:
        path = Path(candidate)
        if path.is_file():
            return path
    raise RuntimeError(f"missing firmware file; set {env_name}")


def run(command, **kwargs):
    subprocess.run([str(item) for item in command], check=True, **kwargs)


def boot(qemu, code, variables, disk, work, name, marker, timeout=30):
    serial = work / f"{name}.serial"
    debug = work / f"{name}.debug"
    errors = work / f"{name}.qemu.log"
    command = [qemu, "-machine", "q35,smm=on",
               "-cpu", os.environ.get("AETHER_QEMU_CPU", "EPYC-v4"),
               "-m", "256M", "-display", "none", "-monitor", "none",
               "-serial", f"file:{serial}", "-debugcon", f"file:{debug}",
               "-global", "isa-debugcon.iobase=0xe9", "-no-reboot", "-no-shutdown",
               "-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
               "-drive", f"if=pflash,unit=1,format=raw,file={variables}",
               "-drive", f"format=raw,file={disk},if=ide"]
    with errors.open("wb") as output:
        process = subprocess.Popen(command, stdout=output, stderr=output)
        try:
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline and process.poll() is None:
                current = serial.read_bytes() if serial.exists() else b""
                if marker in current:
                    return current
                time.sleep(0.1)
            current = serial.read_bytes() if serial.exists() else b""
            raise AssertionError(
                f"{name}: missing {marker!r}; serial={current[-1200:]!r}; "
                f"qemu={(errors.read_bytes() if errors.exists() else b'')[-1000:]!r}")
        finally:
            if process.poll() is None:
                process.terminate()
            try:
                process.wait(timeout=4)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def main():
    qemu = required_tool("AETHER_QEMU", "qemu-system-x86_64")
    virt_fw_vars = required_tool("AETHER_VIRT_FW_VARS", "virt-fw-vars")
    openssl = required_tool("AETHER_OPENSSL", "openssl")
    mcopy = required_tool("AETHER_MCOPY", "mcopy")
    code = required_file("AETHER_OVMF_SECURE_CODE", (
        "/usr/share/edk2/ovmf/OVMF_CODE.secboot.fd",
        "/usr/share/OVMF/OVMF_CODE.secboot.fd"))
    template_vars = required_file("AETHER_OVMF_SECURE_VARS", (
        "/usr/share/edk2/ovmf/OVMF_VARS.secboot.fd",
        "/usr/share/OVMF/OVMF_VARS.secboot.fd"))

    build = ROOT / "build"
    loader = build / "BOOTX64.EFI"
    if not loader.is_file() or not (build / "AETHER-UEFI.img").is_file():
        raise RuntimeError("run make uefi-build first")

    with tempfile.TemporaryDirectory(dir=build, prefix="firmware-secureboot-") as temp:
        work = Path(temp)
        update_private = work / "update.key"
        update_public = work / "update.pub"
        firmware_private = work / "firmware.key"
        cert = work / "firmware.crt"
        secure_image = work / "AETHER-UEFI-secureboot.img"
        enrolled_vars = work / "enrolled-vars.fd"
        run([openssl, "genpkey", "-algorithm", "RSA", "-pkeyopt", "rsa_keygen_bits:2048",
             "-out", update_private], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        run([openssl, "pkey", "-in", update_private, "-pubout", "-out", update_public],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        run([openssl, "req", "-new", "-x509", "-newkey", "rsa:2048", "-nodes",
             "-keyout", firmware_private, "-out", cert, "-subj",
             "/CN=AETHER QEMU Secure Boot Test/", "-days", "1"],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        build_env = dict(os.environ, AETHER_BOOT_PUBLIC_KEY=str(update_public),
                         AETHER_UPDATE_PRIVATE_KEY=str(update_private),
                         AETHER_SECUREBOOT_SIGNING_KEY=str(firmware_private),
                         AETHER_SECUREBOOT_CERT=str(cert),
                         AETHER_SECUREBOOT_OUTPUT=str(secure_image))
        run([sys.executable, ROOT / "scripts/build-secureboot-uefi.py"], env=build_env)
        manifest = json.loads(secure_image.with_name(secure_image.name + ".manifest.json").read_text())
        if hashlib.sha256(secure_image.read_bytes()).hexdigest() != manifest["image_sha256"]:
            raise AssertionError("Secure Boot image manifest digest did not match readback")
        run([virt_fw_vars, "-i", template_vars, "--add-db", OVMF_OWNER, cert,
             "--sb", "-o", enrolled_vars], stdout=subprocess.DEVNULL)

        disks = {}
        variables = {}
        for name in ("signed", "unsigned"):
            disks[name] = work / f"{name}.img"
            variables[name] = work / f"{name}-vars.fd"
            shutil.copyfile(secure_image, disks[name])
            shutil.copyfile(enrolled_vars, variables[name])
        run([mcopy, "-o", "-i", disks["unsigned"], loader,
             "::/EFI/BOOT/BOOTX64.EFI"])

        signed_serial = boot(qemu, code, variables["signed"], disks["signed"],
                             work, "signed", BOOT_OK)
        if b"Firmware: UEFI" not in signed_serial:
            raise AssertionError("signed loader reached the kernel without UEFI identity")
        unsigned_serial = boot(qemu, code, variables["unsigned"], disks["unsigned"],
                               work, "unsigned", DENIED)
        if BOOT_OK in unsigned_serial:
            raise AssertionError("unsigned loader ran despite Secure Boot enforcement")
        print("OVMF Secure Boot: signed AETHER EFI loader booted; unsigned loader was rejected with Access Denied")


if __name__ == "__main__":
    main()
