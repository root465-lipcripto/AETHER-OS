#!/usr/bin/env python3
"""Build a provisioned UEFI image from operator-owned kernel and firmware keys."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from cryptography import x509
from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import boot_slots
import update_package


def required_path(name):
    value = os.environ.get(name)
    if not value:
        raise ValueError(f"set {name} to an existing file")
    path = Path(value).expanduser().resolve()
    if not path.is_file():
        raise ValueError(f"{name} does not point to a file: {path}")
    return path


def tool(env_name, command):
    value = os.environ.get(env_name) or shutil.which(command)
    if not value:
        raise ValueError(f"{command} is required; set {env_name} to its path")
    return value


def run(command, **kwargs):
    subprocess.run([str(item) for item in command], check=True, **kwargs)


def atomic_write(path, data):
    import tempfile
    fd, name = tempfile.mkstemp(prefix=f".{path.name}.", dir=path.parent)
    temporary = Path(name)
    try:
        with os.fdopen(fd, "wb") as destination:
            destination.write(data)
            destination.flush()
            os.fsync(destination.fileno())
        os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)


def main():
    boot_public_path = required_path("AETHER_BOOT_PUBLIC_KEY")
    update_private_path = required_path("AETHER_UPDATE_PRIVATE_KEY")
    firmware_private_path = required_path("AETHER_SECUREBOOT_SIGNING_KEY")
    firmware_cert_path = required_path("AETHER_SECUREBOOT_CERT")
    public = update_package.public_key(boot_public_path)
    update_private = serialization.load_pem_private_key(update_private_path.read_bytes(), None)
    if (not isinstance(update_private, rsa.RSAPrivateKey) or update_private.key_size != 2048 or
            update_private.public_key().public_numbers() != public.public_numbers()):
        raise ValueError("AETHER_UPDATE_PRIVATE_KEY does not match AETHER_BOOT_PUBLIC_KEY")
    firmware_private = serialization.load_pem_private_key(firmware_private_path.read_bytes(), None)
    firmware_cert = x509.load_pem_x509_certificate(firmware_cert_path.read_bytes())
    firmware_public = firmware_cert.public_key()
    if (not isinstance(firmware_private, rsa.RSAPrivateKey) or
            not isinstance(firmware_public, rsa.RSAPublicKey) or firmware_private.key_size != 2048 or
            firmware_public.key_size != 2048 or
            firmware_private.public_key().public_numbers() != firmware_public.public_numbers()):
        raise ValueError("Secure Boot signing key and certificate must match and use RSA-2048")

    sbsign = tool("AETHER_SBSIGN", "sbsign")
    sbverify = tool("AETHER_SBVERIFY", "sbverify")
    mcopy = tool("AETHER_MCOPY", "mcopy")
    output = Path(os.environ.get("AETHER_SECUREBOOT_OUTPUT",
                     ROOT / "build/AETHER-UEFI-secureboot.img")).expanduser().resolve()
    output.parent.mkdir(parents=True, exist_ok=True)
    manifest = output.with_name(output.name + ".manifest.json")
    sequence = int(os.environ.get("AETHER_BOOT_SEQUENCE", "1"))
    if not 0 < sequence < 1 << 64:
        raise ValueError("AETHER_BOOT_SEQUENCE must be in [1, 2^64)")

    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="secureboot-image-") as temp:
        work = Path(temp)
        build = work / "build"
        build_env = dict(os.environ, AETHER_BUILD_DIR=str(build),
                         AETHER_BOOT_PUBLIC_KEY=str(boot_public_path))
        run([ROOT / "scripts/build-uefi.sh"], env=build_env)
        data = update_package.pack(update_private, sequence, "kernel", "kernel",
                                   (build / "kernel.bin").read_bytes())
        package_path = work / "SLOTA.PKG"
        package_path.write_bytes(data)
        slots = work / "slots"
        run([sys.executable, ROOT / "tools/boot_slots.py", "--directory", slots,
             "init", "--public-key", boot_public_path, package_path])

        signed_loader = work / "BOOTX64-signed.EFI"
        run([sbsign, "--key", firmware_private_path, "--cert", firmware_cert_path,
             "--output", signed_loader, build / "BOOTX64.EFI"])
        run([sbverify, "--cert", firmware_cert_path, signed_loader])
        staged = work / "secureboot.img"
        shutil.copyfile(build / "AETHER-UEFI.img", staged)
        run([mcopy, "-o", "-i", staged, signed_loader, "::/EFI/BOOT/BOOTX64.EFI"])
        for name in (boot_slots.SLOTS[0], *boot_slots.RECORDS):
            run([mcopy, "-o", "-i", staged, slots / name, f"::/AETHER/{name}"])

        verify = work / "verify"
        verify.mkdir()
        loader_readback = verify / "BOOTX64.EFI"
        slot_readback = verify / boot_slots.SLOTS[0]
        run([mcopy, "-i", staged, "::/EFI/BOOT/BOOTX64.EFI", loader_readback])
        run([mcopy, "-i", staged, f"::/AETHER/{boot_slots.SLOTS[0]}", slot_readback])
        if loader_readback.read_bytes() != signed_loader.read_bytes():
            raise OSError("signed loader readback differs from staged loader")
        run([sbverify, "--cert", firmware_cert_path, loader_readback])
        seq, kind, target, size = update_package.verify(public, slot_readback.read_bytes(), 0)
        state = boot_slots.read_state(slots)[1]
        if ((seq, kind, target) != (sequence, update_package.KINDS["kernel"], "kernel") or
                state.confirmed_sequence != sequence or state.trial_slot != boot_slots.NONE):
            raise OSError("staged package or initial boot records failed readback validation")

        image = staged.read_bytes()
        digest = lambda content: hashlib.sha256(content).hexdigest()
        metadata = {
            "format": "AETHER Secure Boot UEFI image manifest v1",
            "image_bytes": len(image),
            "image_sha256": digest(image),
            "loader_sha256": digest(loader_readback.read_bytes()),
            "kernel_package_sha256": digest(slot_readback.read_bytes()),
            "kernel_package_sequence": seq,
            "kernel_payload_bytes": size,
            "boot_public_key_sha256": digest(boot_public_path.read_bytes()),
            "firmware_certificate_sha256": digest(firmware_cert_path.read_bytes()),
            "secure_boot_loader_signature_verified": True,
        }
        atomic_write(output, image)
        atomic_write(manifest, (json.dumps(metadata, indent=2, sort_keys=True) + "\n").encode())
        print(f"Built and verified Secure Boot image: {output}")
        print(f"Manifest: {manifest}")


if __name__ == "__main__":
    try:
        main()
    except (OSError, TypeError, ValueError, subprocess.CalledProcessError) as error:
        raise SystemExit(f"secure UEFI image: {error}") from error
