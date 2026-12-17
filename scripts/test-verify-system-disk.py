#!/usr/bin/env python3
"""Exercise the read-only system image verifier with disposable file copies."""
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import verify_system_disk as verify
import gpt


def main():
    original = ROOT / "build/AETHER-system.raw"
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="verify-test-") as tmp:
        work = Path(tmp)
        manifest = work / "manifest.json"
        cli = [sys.executable, ROOT / "tools/verify_system_disk.py"]

        def run(path, *args):
            return subprocess.run([*cli, path, *args], capture_output=True, text=True)

        result = run(original, "--manifest", manifest)
        assert result.returncode == 0, result.stderr
        report = json.loads(manifest.read_text())
        with original.open("rb") as image:
            assert hashlib.file_digest(image, "sha256").hexdigest() == report["sha256"]
        assert run(original, "--manifest", manifest).returncode != 0
        link = work / "link"
        link.symlink_to(original)
        assert run(link).returncode != 0
        assert run(Path("/dev/null")).returncode != 0
        logical = report["logical_sector_bytes"]
        parts = {p["type"]: p for p in report["partitions"]}
        kernel = (ROOT / "build/kernel.bin").read_bytes()

        def damaged(name, offset, replacement, message):
            copy = work / name
            shutil.copyfile(original, copy)
            with copy.open("r+b") as image:
                image.seek(offset)
                old = image.read(len(replacement))
                image.seek(offset)
                image.write(replacement if replacement != old else bytes([old[0] ^ 1]))
            result = run(copy)
            assert result.returncode and message in result.stderr, (name, result.stderr)
            copy.unlink()

        damaged("primary.raw", logical + 16, b"\0\0\0\0", "GPT header checksum")
        size = original.stat().st_size
        damaged("backup.raw", size - logical + 16, b"\0\0\0\0", "GPT header checksum")
        afs = parts[str(gpt.AFS_TYPE)]
        damaged("afs.raw", afs["first_lba"] * logical, b"BROKEN!!", "superblock")
        bios = parts.get(str(gpt.BIOS_TYPE))
        if bios:
            with original.open("rb") as image:
                data = verify.read_at(image, bios["first_lba"] * logical,
                                      (bios["last_lba"] - bios["first_lba"] + 1) * logical)
            at = data.find(kernel)
            assert at >= 0, "built kernel missing from BIOS partition"
            damaged("bios.raw", bios["first_lba"] * logical + at + 100, b"\0",
                    "BIOS and UEFI kernels differ")
        corrupt = bytearray(kernel)
        corrupt[100] ^= 1
        try:
            verify.verify_kernel(corrupt)
        except ValueError as exc:
            assert "checksum" in str(exc)
        else:
            raise AssertionError("corrupt kernel accepted")

        # Make both GPT copies internally valid while creating an overlap.
        overlap = work / "overlap.raw"
        shutil.copyfile(original, overlap)
        with overlap.open("r+b") as image:
            last = size // logical - 1
            blocks = gpt.ENTRIES * gpt.ENTRY_SIZE // logical
            table = bytearray(verify.read_at(image, 2 * logical, blocks * logical))
            start = struct.unpack_from("<Q", table, 32)[0]
            struct.pack_into("<Q", table, gpt.ENTRY_SIZE + 32, start)
            for table_lba, header_lba in ((2, 1), (last - blocks, last)):
                header = bytearray(verify.read_at(image, header_lba * logical, logical))
                struct.pack_into("<I", header, 88, zlib.crc32(table) & 0xffffffff)
                struct.pack_into("<I", header, 16, 0)
                struct.pack_into("<I", header, 16, zlib.crc32(header[:92]) & 0xffffffff)
                image.seek(table_lba * logical)
                image.write(table)
                image.seek(header_lba * logical)
                image.write(header)
        result = run(overlap)
        assert result.returncode and "overlapping partitions" in result.stderr, result.stderr
    print("System image verification, manifest and corruption rejection passed")


if __name__ == "__main__":
    main()
