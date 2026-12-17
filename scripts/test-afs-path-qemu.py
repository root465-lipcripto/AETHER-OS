#!/usr/bin/env python3
"""Verify hierarchical AFS reads and legacy root operations in QEMU."""
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
boot = runpy.run_path(str(ROOT / "scripts/test-afs-rename-qemu.py"))["boot"]


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="afs-path-") as tmp:
        work = Path(tmp)
        for source, name in (("afs_path_init.c", "init"), ("afs_path_denied.c", "deny")):
            subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests" / source,
                            work / (name + ".aex"), name], check=True, stdout=subprocess.DEVNULL)
        plain, nested = work / "plain", work / "nested"
        plain.write_bytes(b"hello")
        nested.write_bytes(bytes((i * 17 + 3) & 255 for i in range(8193)))
        for firmware in ("bios", "uefi"):
            disk = work / (firmware + ".afs")
            afs.format_image(disk, 2 * 1024 * 1024)
            afs.put_file(disk, "init.aex", work / "init.aex")
            afs.put_file(disk, "deny.aex", work / "deny.aex")
            afs.make_dir(disk, "docs")
            afs.make_dir(disk, "docs/nested")
            afs.put_file(disk, "docs/nested/note.txt", nested)
            afs.put_file(disk, "plain.txt", plain)
            deep = ""
            for _ in range(14):
                deep = deep + "/d" if deep else "d"
                afs.make_dir(disk, deep)
            boot(work, disk, firmware, b"AETHER PATH PASS", failure=b"AETHER PATH FAILED")
            report = afs.inspect_image(disk)
            assert report["directory_count"] == 19 and report["file_count"] == 5
            boot(work, disk, firmware, b"AETHER PATH PASS", failure=b"AETHER PATH FAILED")
            afs.inspect_image(disk)
            print(f"{firmware}: nested reads, listing, rights and root writes passed", flush=True)


if __name__ == "__main__":
    main()
