#!/usr/bin/env python3
"""Verify real block read-ahead, IRQ delivery and write coherence in QEMU."""
import os
from pathlib import Path
import runpy
import selectors
import struct
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs

guest_command = runpy.run_path(str(ROOT / "scripts/test-virtio-recovery.py"))["guest_command"]


def verify_payload(disk):
    layout = afs.inspect_image(disk)
    with disk.open("rb") as image:
        directory = afs.read_block(image, layout["root_dir_block"])
        count = struct.unpack_from("<I", directory, 8)[0]
        for index in range(2, count):
            offset = afs.DIR_HEADER_SIZE + index * afs.DIR_ENTRY_SIZE
            inode, _, length = struct.unpack_from("<IBB", directory, offset)
            if directory[offset + 8:offset + 8 + length] != b"payload.bin":
                continue
            image.seek(layout["inode_start"] * afs.BLOCK_SIZE + (inode - 1) * afs.INODE_SIZE)
            fields = struct.unpack_from("<HHIIIIIIQQQQ", image.read(afs.INODE_SIZE), 4)
            size, extent = fields[8], fields[10]
            image.seek(extent * afs.BLOCK_SIZE)
            expected = bytes(((i * 17 + (i // 4096) * 31 + 3) ^ 0x5a) & 255
                             for i in range(12288))
            assert size == len(expected) and image.read(size) == expected
            return
    raise AssertionError("Written payload.bin not found")


def run(command, expect_irq, expect_fallback=False):
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as proc:
        output = bytearray()
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(proc.stdout, selectors.EVENT_READ)
                deadline = time.monotonic() + 40
                while time.monotonic() < deadline:
                    for key, _ in selector.select(1):
                        part = os.read(key.fd, 4096)
                        if not part:
                            raise RuntimeError(f"QEMU exited: {output[-3000:]!r}")
                        output.extend(part)
                    if b"AETHER VIRTIO PREFETCH FAILED" in output:
                        raise AssertionError(output[-3000:])
                    if b"AETHER VIRTIO PREFETCH PASS" in output:
                        assert b"AETHER VIRTIO BLOCK PREFETCH CACHE HIT" in output, output[-3000:]
                        irq = b"AETHER VirtIO block MSI-X completion observed" in output
                        assert irq == expect_irq, output[-3000:]
                        if expect_fallback:
                            assert b"AETHER VIRTIO BLOCK MSI-X FALLBACK PASS" in output, output[-3000:]
                            assert b"AETHER VIRTIO BLOCK PREFETCH ERROR INJECTED" in output, output[-3000:]
                        return
                raise TimeoutError(output[-3000:])
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()


def main():
    build = ROOT / "build/virtio-prefetch"
    env = dict(os.environ, AETHER_BUILD_DIR=str(build), AETHER_TEST_VIRTIO_BLK="3")
    subprocess.run([ROOT / "scripts/build-uefi.sh"], env=env, check=True, stdout=subprocess.DEVNULL)
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        work = Path(tmp)
        app, payload = work / "init.aex", work / "payload.bin"
        subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests/virtio_prefetch.c",
                        app, "virtio-prefetch"], check=True, stdout=subprocess.DEVNULL)
        payload.write_bytes(bytes((i * 17 + (i // 4096) * 31 + 3) & 255 for i in range(12288)))
        for firmware in ("bios", "uefi"):
            for mode, option, irq in (
                    ("modern", "disable-legacy=on", True),
                    ("transitional", "disable-legacy=off", True),
                    ("no-msix", "disable-legacy=on,vectors=0", False),
                    ("legacy", "disable-modern=on", False)):
                disk = work / f"{firmware}-{mode}.raw"
                afs.format_image(disk, 1024 * 1024)
                afs.put_file(disk, "init.aex", app)
                afs.put_file(disk, "payload.bin", payload)
                command = guest_command(firmware, mode, build, work)
                command += ["-smp", "4", "-drive", f"if=none,id=afs,format=raw,file={disk}",
                            "-device", f"virtio-blk-pci,drive=afs,{option}"]
                run(command, irq)
                verify_payload(disk)
                print(f"{firmware}: {mode} read-ahead, cache and write coherence passed", flush=True)
        fallback_build = ROOT / "build/virtio-prefetch-fallback"
        env = dict(os.environ, AETHER_BUILD_DIR=str(fallback_build), AETHER_TEST_VIRTIO_BLK="4")
        subprocess.run([ROOT / "scripts/build-uefi.sh"], env=env, check=True, stdout=subprocess.DEVNULL)
        for firmware in ("bios", "uefi"):
            disk = work / f"{firmware}-fallback.raw"
            afs.format_image(disk, 1024 * 1024)
            afs.put_file(disk, "init.aex", app)
            afs.put_file(disk, "payload.bin", payload)
            command = guest_command(firmware, "fallback", fallback_build, work)
            command += ["-smp", "4", "-drive", f"if=none,id=afs,format=raw,file={disk}",
                        "-device", "virtio-blk-pci,drive=afs,disable-legacy=on"]
            run(command, False, expect_fallback=True)
            verify_payload(disk)
            print(f"{firmware}: rejected MSI-X assignment fallback passed", flush=True)


if __name__ == "__main__":
    main()
