#!/usr/bin/env python3
"""Verify signed update packages in an AEX task under BIOS and UEFI."""
import os
from pathlib import Path
import selectors
import runpy
import hashlib
import struct
import shutil
import subprocess
import sys
import tempfile
import time

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import rsa

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
import update_package as package


def run_case(work, firmware, image, expected, label, stage=False, guest_command=None):
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    command = [qemu, "-machine", "pc" if firmware == "BIOS" else "q35",
               "-cpu", os.environ.get("AETHER_QEMU_CPU", "qemu64"), "-m", "256M",
               "-display", "none", "-serial", "stdio", "-monitor", "none",
               "-no-reboot", "-no-shutdown"]
    if firmware == "UEFI":
        variables = work / "vars.fd"
        shutil.copyfile(os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd"), variables)
        command += ["-drive", "if=pflash,unit=0,format=raw,readonly=on,file=" +
                    os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd"),
                    "-drive", f"if=pflash,unit=1,format=raw,file={variables}"]
    boot = ROOT / "build" / ("AETHER.img" if firmware == "BIOS" else "AETHER-UEFI.img")
    command += ["-drive", f"format=raw,snapshot=on,file={boot},if=ide",
                "-drive", f"if=none,id=afs,format=raw,{'snapshot=off' if stage else 'snapshot=on'},file={image}",
                "-device", "virtio-blk-pci,drive=afs,disable-modern=on"]
    with (work / "errors").open("wb") as errors:
        proc = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=errors)
        output = bytearray()
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(proc.stdout, selectors.EVENT_READ)

                def wait(marker):
                    deadline = time.monotonic() + 60
                    while marker not in output:
                        if time.monotonic() > deadline or proc.poll() is not None:
                            raise AssertionError(f"{firmware}/{label}: missing {marker!r}: {output[-3000:]!r}")
                        if selector.select(0.5):
                            data = os.read(proc.stdout.fileno(), 4096)
                            if not data:
                                raise RuntimeError("serial closed")
                            output.extend(data)
                wait(b"aether> ")
                proc.stdin.write(guest_command or (b"stage-update\n" if stage else b"start-read update-check\n"))
                proc.stdin.flush()
                wait(expected)
            print(f"{firmware}: update {label} verified", flush=True)
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
            proc.stdin.close()
            proc.stdout.close()


def corrupt_chunk(image, name):
    with image.open("r+b") as disk:
        layout = afs.parse_superblock(afs.read_block(disk, 0), image.stat().st_size, "superblock")
        directory = afs.read_block(disk, layout["root_dir_block"])
        for index in range(2, struct.unpack_from("<I", directory, 8)[0]):
            offset = afs.DIR_HEADER_SIZE + index * afs.DIR_ENTRY_SIZE
            length = directory[offset + 5]
            if directory[offset + 8:offset + 8 + length] != name.encode():
                continue
            inode = struct.unpack_from("<I", directory, offset)[0]
            disk.seek(layout["inode_start"] * afs.BLOCK_SIZE + (inode - 1) * afs.INODE_SIZE + 48)
            block = struct.unpack("<Q", disk.read(8))[0]
            disk.seek(block * afs.BLOCK_SIZE)
            byte = disk.read(1)
            disk.seek(block * afs.BLOCK_SIZE)
            disk.write(bytes([byte[0] ^ 1]))
            disk.flush()
            os.fsync(disk.fileno())
            return
    raise AssertionError(f"missing {name}")


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="signed-update-") as directory:
        work = Path(directory)
        key = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        public = work / "public.pem"
        public.write_bytes(key.public_key().public_bytes(serialization.Encoding.PEM,
                            serialization.PublicFormat.SubjectPublicKeyInfo))
        checker = work / "update-check.aex"
        subprocess.run([ROOT / "scripts/build-update-check.py", "--public-key", public,
                        "--installed-sequence", "41", "--output", checker], check=True)
        stage = work / "update-stage.aex"
        subprocess.run([ROOT / "scripts/build-update-check.py", "--public-key", public,
                        "--installed-sequence", "41", "--stage", "--output", stage], check=True)
        candidate_check = work / "candidate-check.aex"
        subprocess.run([ROOT / "scripts/build-update-check.py", "--public-key", public,
                        "--installed-sequence", "41", "--candidate", "--output", candidate_check], check=True)
        subprocess.run(["as", "--64", "-o", work / "init.o", ROOT / "examples/init.S"], check=True)
        for section in ("text", "data"):
            subprocess.run(["objcopy", "-O", "binary", f"--only-section=.{section}",
                            work / "init.o", work / section], check=True)
        subprocess.run([sys.executable, ROOT / "tools/aex.py", "pack", work / "init.aex",
                        "--code", work / "text", "--data", work / "data",
                        "--bss-size", "0", "--stack-pages", "2"], check=True, stdout=subprocess.DEVNULL)
        payload = bytes(range(256)) * 37
        valid = package.pack(key, 42, "aex", "editor", payload)
        signature = bytearray(valid)
        signature[100] ^= 1
        digest = bytearray(valid)
        digest[-1] ^= 1
        cases = [
            ("valid", valid, b"AETHER UPDATE VERIFIED", ("BIOS", "UEFI")),
            ("signature", bytes(signature), b"AETHER UPDATE SIGNATURE REJECTED", ("UEFI",)),
            ("digest", bytes(digest), b"AETHER UPDATE DIGEST REJECTED", ("UEFI",)),
            ("rollback", package.pack(key, 41, "aex", "editor", payload),
             b"AETHER UPDATE ROLLBACK REJECTED", ("UEFI",)),
            ("truncated", valid[:-1], b"AETHER UPDATE LENGTH REJECTED", ("UEFI",)),
            ("trailing", valid+b"x", b"AETHER UPDATE LENGTH REJECTED", ("UEFI",)),
        ]
        read_file = runpy.run_path(str(ROOT / "scripts/test-storage-writes.py"))["read_file"]
        largest = package.pack(key, 42, "aex", "editor", b"x" * (65536 * 6 - 352))
        kernel = package.pack(key, 42, "kernel", "kernel", (ROOT / "build/kernel.bin").read_bytes())
        oversized = package.pack(key, 42, "aex", "editor", b"x" * (65536 * 6 + 1 - 352))
        for label, data, marker in (("stage-valid", valid, b"AETHER UPDATE STAGED"),
                ("stage-invalid", bytes(digest), b"AETHER UPDATE DIGEST REJECTED"),
                ("stage-kernel", kernel, b"AETHER UPDATE STAGED"),
                ("stage-limit", largest, b"AETHER UPDATE STAGED"),
                ("stage-oversized", oversized, b"AETHER UPDATE STAGING LENGTH REJECTED")):
            image = work / f"{label}.afs"
            afs.format_image(image, 2 * 1024 * 1024)
            (work / "package").write_bytes(data)
            (work / "previous").write_bytes(b"previous candidate")
            for name, path in (("init.aex", work / "init.aex"), ("update-stage", stage),
                               ("update.pkg", work / "package"), ("candidate.pkg", work / "previous"),
                               ("candidate-check", candidate_check)):
                afs.put_file(image, name, path)
            run_case(work, "UEFI", image, marker, label, stage=True)
            if label == "stage-valid":
                run_case(work, "BIOS", image, marker, "stage-valid", stage=True)
                # A global read grant alone must not permit staging.
                run_case(work, "BIOS", image, b"AETHER UPDATE STAGING WRITE FAILED",
                         "stage-without-write", stage=True, guest_command=b"start-read update-stage\n")
            candidate = read_file(image, "candidate.pkg")
            if label in ("stage-kernel", "stage-limit"):
                if len(candidate) != 48 or candidate[:8] != b"AETHSTG1":
                    raise AssertionError(f"{label}: missing staged descriptor")
                size = struct.unpack_from("<Q", candidate, 8)[0]
                parts = [read_file(image, f"candidate.{i}") for i in range((size + 65535) // 65536)]
                reconstructed = b"".join(parts)
                if size != len(data) or reconstructed != data or hashlib.sha256(data).digest() != candidate[16:]:
                    raise AssertionError(f"{label}: staged chunks differ after shutdown")
                package.verify(key.public_key(), reconstructed, 41)
            elif candidate != (data if label == "stage-valid" else b"previous candidate"):
                raise AssertionError(f"{label}: candidate differs after shutdown")
            if label in ("stage-valid", "stage-kernel", "stage-limit"):
                run_case(work, "UEFI", image, b"AETHER UPDATE VERIFIED", label + "-readback",
                         guest_command=b"start-read candidate-check\n")
            if label == "stage-kernel":
                # Corrupt a chunk on the disposable image and verify rejection after reboot.
                corrupt_chunk(image, "candidate.0")
                run_case(work, "UEFI", image, b"AETHER UPDATE CANDIDATE REJECTED",
                         "stage-corrupt", guest_command=b"start-read candidate-check\n")
        for label, data, marker, firmware_list in cases:
            image = work / f"{label}.afs"
            afs.format_image(image, 2 * 1024 * 1024)
            (work / "package").write_bytes(data)
            for name, path in (("init.aex", work / "init.aex"), ("update-check", checker),
                               ("update.pkg", work / "package")):
                afs.put_file(image, name, path)
            for firmware in firmware_list:
                run_case(work, firmware, image, marker, label)


if __name__ == "__main__":
    main()
