#!/usr/bin/env python3
"""Verify direct UEFI boot and AFS persistence on 4 KiB NVMe media."""
import hashlib
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
import system_disk

helpers = runpy.run_path(str(ROOT / "scripts/test-system-disk-qemu.py"))
command, run, afs_extent, read_file = (helpers[name] for name in
                                       ("command", "run", "afs_extent", "read_file"))


def outside_hash(path, start, end):
    digest = hashlib.sha256()
    with path.open("rb") as f:
        remaining = start
        while remaining:
            data = f.read(min(1024 * 1024, remaining))
            if not data:
                raise AssertionError("short disk")
            digest.update(data)
            remaining -= len(data)
        f.seek(end)
        while data := f.read(1024 * 1024):
            digest.update(data)
    return digest.digest()


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="system-4k-") as tmp:
        work = Path(tmp)
        desktop = ROOT / "build/AETHER-system-4k.raw"
        run(command(work, desktop, "nvme", logical=4096, snapshot=True),
            b"AETHER USER COMPOSITOR SERVICE READY")
        print("4 KiB NVMe: desktop booted from GPT system disk", flush=True)
        esp, volume, disk, init = (work / n for n in ("esp.img", "afs.raw", "disk.raw", "init.aex"))
        system_disk.make_esp(ROOT / "build/BOOTX64.EFI", ROOT / "build/kernel.bin", esp, 4096)
        subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests/gpt_init.c", init, "init"],
                       check=True, stdout=subprocess.DEVNULL)
        afs.format_image(volume, 2 * 1024 * 1024)
        afs.put_file(volume, "init.aex", init)
        system_disk.build(esp, volume, disk, logical=4096)
        start, end = afs_extent(disk, 4096)
        original = outside_hash(disk, start, end)
        for value, marker in ((1, b"AETHER GPT WRITE PASS"), (2, b"AETHER GPT REMOUNT PASS")):
            run(command(work, disk, "nvme", logical=4096), marker)
            assert outside_hash(disk, start, end) == original
            extracted = work / "extract.afs"
            with disk.open("rb") as f:
                f.seek(start)
                extracted.write_bytes(f.read(end - start))
            afs.inspect_image(extracted)
            assert read_file(extracted, "saved.bin") == bytes((i * 17 + value) & 255 for i in range(8193))
        print("4 KiB NVMe: AFS writes, remount and non-AFS bytes verified", flush=True)


if __name__ == "__main__":
    main()
