#!/usr/bin/env python3
"""Verify exact-path capability isolation and persistence on both firmware paths."""
from pathlib import Path
import runpy
import subprocess
import struct
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
boot = runpy.run_path(str(ROOT / "scripts/test-afs-rename-qemu.py"))["boot"]


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="path-cap-") as tmp:
        work = Path(tmp)
        for source, name in (("afs_path_cap_init.c", "init"), ("afs_path_cap_worker.c", "cap-worker"),
                             ("afs_cap_delegate.c", "cap-delegate")):
            subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests" / source,
                            work / (name + ".aex"), name], check=True, stdout=subprocess.DEVNULL)
        payload = work / "payload"
        payload.write_bytes(b"seed")
        parent = "documents-with-a-long-name-for-testing"
        name = "notes-with-another-long-name.txt"
        for firmware in ("bios", "uefi"):
            disk = work / (firmware + ".afs")
            afs.format_image(disk, 1024 * 1024)
            afs.put_file(disk, "init.aex", work / "init.aex")
            afs.put_file(disk, "cap-worker.aex", work / "cap-worker.aex")
            afs.put_file(disk, "cap-delegate.aex", work / "cap-delegate.aex")
            afs.make_dir(disk, parent)
            afs.put_file(disk, parent + "/" + name, payload)
            afs.put_file(disk, parent + "/other.txt", payload)
            for _ in range(2):
                boot(work, disk, firmware, b"AETHER PATH CAP PASS", failure=b"AETHER PATH CAP FAILED")
                afs.inspect_image(disk)
                with disk.open("rb") as image:
                    layout = afs.parse_superblock(afs.read_block(image, 0), disk.stat().st_size, "superblock")
                    directory = afs.resolve_directory(image, layout, [parent.encode()])[1]
                    data = afs.read_block(image, directory)
                    for i in range(2, struct.unpack_from("<I", data, 8)[0]):
                        at = 64 + i * 64
                        if data[at + 8:at + 8 + data[at + 5]] != name.encode():
                            continue
                        inode_id = struct.unpack_from("<I", data, at)[0]
                        image.seek(layout["inode_start"] * 4096 + (inode_id - 1) * 128)
                        inode = image.read(128)
                        block = struct.unpack_from("<Q", inode, 48)[0]
                        assert afs.read_block(image, block)[:4] == b"done"
                        break
                    else:
                        raise AssertionError("scoped file missing")
            print(f"{firmware}: long path, isolated rights and remount passed", flush=True)


if __name__ == "__main__":
    main()
