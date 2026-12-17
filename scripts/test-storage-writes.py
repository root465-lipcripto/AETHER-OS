#!/usr/bin/env python3
"""Exercise task-owned writes, cancellation and error recovery on disposable AFS."""
import os
from pathlib import Path
import selectors
import struct
import subprocess
import sys
import tempfile
import time
import runpy

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
guest_command = runpy.run_path(str(ROOT / "scripts/test-virtio-recovery.py"))["guest_command"]


def pattern(size, value):
    return bytes((i * 13 + value) & 255 for i in range(size))


def read_file(path, name):
    with path.open("rb") as image:
        layout = afs.parse_superblock(afs.read_block(image, 0), path.stat().st_size, "superblock")
        directory = afs.read_block(image, layout["root_dir_block"])
        for index in range(2, struct.unpack_from("<I", directory, 8)[0]):
            offset = afs.DIR_HEADER_SIZE + index * afs.DIR_ENTRY_SIZE
            length = directory[offset + 5]
            if directory[offset + 8:offset + 8 + length] != name.encode():
                continue
            inode_id = struct.unpack_from("<I", directory, offset)[0]
            image.seek(layout["inode_start"] * afs.BLOCK_SIZE + (inode_id - 1) * afs.INODE_SIZE)
            inode = image.read(afs.INODE_SIZE)
            size = struct.unpack_from("<Q", inode, 32)[0]
            start = struct.unpack_from("<Q", inode, 48)[0]
            image.seek(start * afs.BLOCK_SIZE)
            return image.read(size)
    raise AssertionError(f"missing {name}")


def run(command, marker):
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as process:
        output = bytearray()
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(process.stdout, selectors.EVENT_READ)
                deadline = time.monotonic() + 60
                while time.monotonic() < deadline:
                    for key, _ in selector.select(1):
                        part = os.read(key.fd, 4096)
                        if not part:
                            raise RuntimeError(output[-4000:])
                        output.extend(part)
                    if b"AETHER ASYNC WRITE FAILED" in output:
                        raise AssertionError(output[-4000:])
                    if marker in output:
                        return
                raise TimeoutError(output[-4000:])
        finally:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def main():
    selected = set(sys.argv[1:] or ("normal", "delayed", "error"))
    if selected - {"normal", "delayed", "error"}:
        raise SystemExit("usage: test-storage-writes.py [normal] [delayed] [error]")
    base = ROOT / "build"
    base.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=base, prefix="storage-writes-") as tmp:
        work = Path(tmp)
        worker = work / "worker.aex"
        subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests/storage_write_worker.c",
                        worker, "worker"], check=True, stdout=subprocess.DEVNULL)
        payload = work / "payload"
        payload.write_bytes(pattern(8193, 0))
        for mode, flag, source in (("normal", 0, "storage_write_init.c"),
                                   ("delayed", 1, "storage_write_delayed.c"),
                                   ("error", 2, "storage_write_error.c")):
            if mode not in selected:
                continue
            init = work / (mode + ".aex")
            subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests" / source,
                            init, "init"], check=True, stdout=subprocess.DEVNULL)
            build = base / ("storage-writes-" + mode)
            subprocess.run([ROOT / "scripts/build-uefi.sh"], check=True, stdout=subprocess.DEVNULL,
                           env=dict(os.environ, AETHER_BUILD_DIR=str(build),
                                    AETHER_TEST_STORAGE_WAIT=str(flag)))
            for firmware in ("bios", "uefi"):
                for cpus in (1, 4):
                    for device, option in (("modern", "disable-legacy=on"),
                                           ("no-msix", "disable-legacy=on,vectors=0"),
                                           ("legacy", "disable-modern=on")):
                        if mode == "error" and (cpus != 1 or device == "legacy"):
                            continue
                        disk = work / f"{mode}-{firmware}-{cpus}-{device}.raw"
                        afs.format_image(disk, 1024 * 1024)
                        for name, file in (("init.aex", init), ("worker", worker), ("payload.bin", payload)):
                            afs.put_file(disk, name, file)
                        command = guest_command(firmware, device, build, work)
                        command += ["-smp", str(cpus), "-drive", f"if=none,id=afs,format=raw,file={disk}",
                                    "-device", f"virtio-blk-pci,drive=afs,{option}"]
                        label = "DELAY" if mode == "delayed" else mode.upper()
                        marker = f"AETHER ASYNC WRITE {label} PASS".encode()
                        run(command, marker)
                        afs.inspect_image(disk)
                        assert read_file(disk, "payload.bin") == pattern(8193, 2 if mode == "delayed" else 1)
                        if mode == "normal":
                            assert read_file(disk, "large") == b""
                        print(f"{mode} {firmware} {cpus} CPU {device} passed", flush=True)


if __name__ == "__main__":
    main()
