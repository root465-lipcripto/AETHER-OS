#!/usr/bin/env python3
"""Verify live AFS-right revocation across a process subtree in BIOS and UEFI QEMU."""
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
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="afs-revoke-") as temp:
        work = Path(temp)
        for source, name in (("afs_revoke_init.c", "afs-revoke-init"),
                             ("afs_revoke_child.c", "afs-revoke-child"),
                             ("afs_revoke_grand.c", "afs-revoke-grand"),
                             ("afs_revoke_path.c", "afs-revoke-path")):
            subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests" / source,
                            work / (name + ".aex"), name], check=True,
                           stdout=subprocess.DEVNULL)
        payload = work / "payload.bin"
        payload.write_bytes(b"seed")
        for firmware in ("bios", "uefi"):
            disk = work / (firmware + ".afs")
            afs.format_image(disk, 1024 * 1024)
            afs.put_file(disk, "init.aex", work / "afs-revoke-init.aex")
            for name in ("afs-revoke-child", "afs-revoke-grand", "afs-revoke-path"):
                afs.put_file(disk, name + ".aex", work / (name + ".aex"))
            afs.put_file(disk, "payload.bin", payload)
            afs.make_dir(disk, "docs")
            afs.put_file(disk, "docs/payload.bin", payload)
            boot(work, disk, firmware, b"AETHER AFS REVOCATION PASS",
                 failure=b"AETHER AFS REVOCATION FAILED")
            afs.inspect_image(disk)
            print(f"{firmware}: live task-subtree AFS revocation passed", flush=True)


if __name__ == "__main__":
    main()
