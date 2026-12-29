#!/usr/bin/env python3
"""Boot the GPT system disk directly in OVMF, with disposable data disks."""
import errno
import os
from pathlib import Path
import selectors
import shutil
import runpy
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
import gpt
import system_disk
read_file = runpy.run_path(str(ROOT / "scripts/test-storage-writes.py"))["read_file"]


def copy_sparse(source: Path, destination: Path) -> None:
    """Preserve unoccupied disk-image ranges when the filesystem supports it."""
    if not hasattr(os, "SEEK_DATA") or not hasattr(os, "SEEK_HOLE"):
        shutil.copyfile(source, destination)
        return
    with source.open("rb") as src, destination.open("wb") as dst:
        size = os.fstat(src.fileno()).st_size
        dst.truncate(size)
        offset = 0
        try:
            while offset < size:
                try:
                    data = os.lseek(src.fileno(), offset, os.SEEK_DATA)
                except OSError as error:
                    if error.errno == errno.ENXIO:
                        break
                    raise
                hole = min(os.lseek(src.fileno(), data, os.SEEK_HOLE), size)
                src.seek(data)
                dst.seek(data)
                remaining = hole - data
                while remaining:
                    chunk = src.read(min(1024 * 1024, remaining))
                    if not chunk:
                        raise OSError("disk image ended inside an allocated extent")
                    dst.write(chunk)
                    remaining -= len(chunk)
                offset = hole
        except OSError as error:
            if error.errno not in (errno.EINVAL, errno.ENOTSUP, errno.EOPNOTSUPP):
                raise
            dst.seek(0)
            dst.truncate()
            src.seek(0)
            shutil.copyfileobj(src, dst)


def command(work, disk, device, extra=None, extra_device=None, logical=512, snapshot=False):
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    code = os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd")
    variables = os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd")
    var = work / "vars.fd"
    shutil.copyfile(variables, var)
    cmd = [qemu, "-machine", "q35", "-cpu", os.environ.get("AETHER_QEMU_CPU", "EPYC-v4"),
           "-smp", "4", "-m", "256M", "-display", "none", "-serial", "stdio",
           "-monitor", "none", "-no-reboot", "-no-shutdown",
           "-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
           "-drive", f"if=pflash,unit=1,format=raw,file={var}"]
    def add(path, kind, name, boot=False):
        mode = ",snapshot=on" if snapshot else ""
        cmd.extend(["-drive", f"if=none,id={name},format=raw,file={path}{mode}"])
        options = ",bootindex=1" if boot else ""
        if kind == "virtio":
            cmd.extend(["-device", f"virtio-blk-pci,drive={name},disable-legacy=on{options}"])
        elif logical == 4096 and boot:
            cmd.extend(["-device", f"nvme,id={name}ctrl,serial={name}",
                        "-device", f"nvme-ns,drive={name},bus={name}ctrl,logical_block_size=4096,physical_block_size=4096{options}"])
        else:
            cmd.extend(["-device", f"nvme,drive={name},serial={name}{options}"])
    if extra:
        add(extra, extra_device, "unrelated")
    add(disk, device, "system", True)
    return cmd


def run(cmd, marker, require_identity=True, expect_rejected=False):
    proc = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT)
    data = bytearray()
    try:
        with selectors.DefaultSelector() as selector:
            selector.register(proc.stdout, selectors.EVENT_READ)
            deadline = time.monotonic() + 75
            while time.monotonic() < deadline:
                if not selector.select(0.5):
                    continue
                part = os.read(proc.stdout.fileno(), 4096)
                if not part:
                    break
                data.extend(part)
                if marker in data:
                    if require_identity:
                        assert b"AETHER UEFI boot ESP identity bound" in data
                    else:
                        assert b"AETHER OS BOOT OK" not in data
                    if expect_rejected:
                        assert b"AETHER block volume layout rejected" in data
                        assert b"AETHER AFS user session started" not in data
                    return
                if b"AETHER GPT FAILED" in data or (
                        b"AETHER block volume layout rejected" in data and not expect_rejected):
                    break
        raise AssertionError(data[-5000:])
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
        proc.stdout.close()


def afs_extent(image, logical=512):
    with image.open("rb") as f:
        f.seek(2 * logical)
        entries = f.read(128 * 128)
    for offset in range(0, len(entries), 128):
        if entries[offset:offset + 16] == gpt.AFS_TYPE.bytes_le:
            import struct
            first, last = struct.unpack_from("<QQ", entries, offset + 32)
            return first * logical, (last + 1) * logical
    raise AssertionError("AFS partition missing")


def main():
    temp_root = Path(os.environ.get("AETHER_TEST_TMPDIR", ROOT / "build"))
    with tempfile.TemporaryDirectory(prefix="system-test-", dir=temp_root) as temp:
        work = Path(temp)
        esp = ROOT / "build/AETHER-UEFI.img"
        desktop = ROOT / "build/AETHER-system.raw"
        for device in ("virtio", "nvme"):
            disk = work / f"desktop-{device}.raw"
            shutil.copyfile(desktop, disk)
            run(command(work, disk, device), b"AETHER IID SECRET READY")
            if device == "virtio":
                start, end = afs_extent(disk)
                secret_image = work / "provisioned-desktop.afs"
                def read_secret():
                    with disk.open("rb") as source, secret_image.open("wb") as target:
                        source.seek(start)
                        target.write(source.read(end - start))
                    afs.inspect_image(secret_image)
                    return read_file(secret_image, "ipv6-iid.key")
                secret = read_secret()
                assert len(secret) == 32 and any(secret), "first boot did not provision a random IID key"
                run(command(work, disk, device), b"AETHER IID SECRET READY")
                assert read_secret() == secret, "IID key changed after reboot"
                print("desktop first boot: random IID key persisted unchanged across reboot", flush=True)
            print(f"{device}: GPT system disk booted desktop from its own AFS partition", flush=True)
        init, volume = work / "init.aex", work / "afs.raw"
        subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests/gpt_init.c", init, "init"],
                       check=True, stdout=subprocess.DEVNULL)
        afs.format_image(volume, 2 * 1024 * 1024)
        afs.put_file(volume, "init.aex", init)
        for device, other_device in (("nvme", "virtio"), ("virtio", "virtio"), ("nvme", "nvme")):
            disk = work / f"test-{device}-{other_device}.raw"
            other = work / f"other-{device}-{other_device}.raw"
            shutil.copyfile(volume, other)
            other_before = other.read_bytes()
            system_disk.build(esp, volume, disk)
            start, end = afs_extent(disk)
            original = disk.read_bytes()
            for value, marker in ((1, b"AETHER GPT WRITE PASS"), (2, b"AETHER GPT REMOUNT PASS")):
                run(command(work, disk, device, other, other_device), marker)
                current = disk.read_bytes()
                assert current[:start] == original[:start] and current[end:] == original[end:]
                assert other.read_bytes() == other_before
                extract = work / "extract.afs"
                extract.write_bytes(current[start:end])
                afs.inspect_image(extract)
                assert read_file(extract, "saved.bin") == bytes((i * 17 + value) & 255 for i in range(8193))
            print(f"{device} boot with unrelated {other_device}: identity, writes and remount passed", flush=True)
        cloned = work / "cloned-system.raw"
        clone = work / "cloned-other.raw"
        system_disk.build(esp, volume, cloned)
        copy_sparse(cloned, clone)
        before = cloned.read_bytes()
        run(command(work, cloned, "nvme", clone, "virtio"),
            b"AETHER AFS user session skipped: no supported block device", expect_rejected=True)
        assert cloned.read_bytes() == before and clone.read_bytes() == before
        print("duplicate ESP identities: ambiguous boot volumes rejected", flush=True)
        for fault in ("corrupt", "missing"):
            broken_esp = work / f"{fault}.esp"
            copy_sparse(esp, broken_esp)
            if fault == "corrupt":
                kernel = work / "damaged.bin"
                data = bytearray((ROOT / "build/kernel.bin").read_bytes())
                data[-1] ^= 1
                kernel.write_bytes(data)
                subprocess.run(["mcopy", "-o", "-i", broken_esp, kernel, "::/AETHER/KERNEL.BIN"],
                               check=True, stdout=subprocess.DEVNULL)
            else:
                subprocess.run(["mdel", "-i", broken_esp, "::/AETHER/KERNEL.BIN"], check=True)
            disk = work / f"broken-{fault}.raw"
            system_disk.build(broken_esp, volume, disk) if fault == "corrupt" else gpt.create_partitioned_image(
                disk, 512, [(gpt.ESP_TYPE, "AETHER EFI", broken_esp), (gpt.AFS_TYPE, "AETHER AFS", volume)])
            run(command(work, disk, "virtio"),
                b"AETHER BOOT ERROR code=0x04" if fault == "corrupt" else b"AETHER BOOT ERROR code=0x08",
                require_identity=False)
            print(f"{fault} kernel: UEFI rejected the system disk before kernel entry", flush=True)


if __name__ == "__main__":
    main()
