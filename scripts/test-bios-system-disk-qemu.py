#!/usr/bin/env python3
"""Exercise BIOS GPT boot, disk identity, persistence and rejection paths."""
import os
from pathlib import Path
import runpy
import shutil
import struct
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
import system_disk

helpers = runpy.run_path(str(ROOT / "scripts/test-system-disk-qemu.py"))
afs_extent = helpers["afs_extent"]
copy_sparse = helpers["copy_sparse"]
read_file = helpers["read_file"]


def command(work, disk, device, extra=None, extra_device="virtio", snapshot=False):
    cmd = [os.environ.get("AETHER_QEMU", "qemu-system-x86_64"),
           "-machine", "q35", "-cpu", os.environ.get("AETHER_QEMU_CPU", "EPYC-v4"),
           "-smp", "4", "-m", "256M", "-display", "none", "-monitor", "none",
           "-serial", f"file:{work / 'serial'}", "-debugcon", f"file:{work / 'debug'}",
           "-global", "isa-debugcon.iobase=0xe9", "-no-reboot", "-no-shutdown"]

    def add(path, kind, name, boot=False):
        mode = ",snapshot=on" if snapshot else ""
        cmd.extend(["-drive", f"if=none,id={name},format=raw,file={path}{mode}"])
        options = ",bootindex=1" if boot else ""
        if kind == "virtio":
            cmd.extend(["-device", f"virtio-blk-pci,drive={name},disable-legacy=on{options}"])
        else:
            cmd.extend(["-device", f"nvme,drive={name},serial={name}{options}"])

    if extra:
        add(extra, extra_device, "other")
    add(disk, device, "system", True)
    return cmd


def run(work, disk, device, marker, extra=None, extra_device="virtio",
        snapshot=False, debug=False, rejected=False):
    for name in ("serial", "debug", "errors"):
        (work / name).write_bytes(b"")
    with (work / "errors").open("wb") as errors:
        proc = subprocess.Popen(command(work, disk, device, extra, extra_device, snapshot),
                                stdout=errors, stderr=errors)
        try:
            deadline = time.monotonic() + 75
            while time.monotonic() < deadline and proc.poll() is None:
                serial = (work / "serial").read_bytes()
                messages = (work / "debug").read_bytes()
                if marker in (messages if debug else serial):
                    if debug:
                        assert b"AETHER OS BOOT OK" not in serial
                    else:
                        assert b"AETHER VBE framebuffer handoff: PASS" in serial
                        if rejected:
                            assert b"AETHER block volume layout rejected" in serial
                            assert b"AETHER AFS user session started" not in serial
                    return
                time.sleep(0.1)
            raise AssertionError((marker, serial[-3000:], messages[-1000:],
                                  (work / "errors").read_bytes()[-1000:]))
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()


def build_disk(esp, volume, output):
    build = ROOT / "build"
    system_disk.build(esp, volume, output, bios_mbr=build / "gpt-boot.bin",
                      bios_stage=build / "gpt-stage.bin", bios_payload=build / "stage2.bin")


def main():
    temp_root = Path(os.environ.get("AETHER_TEST_TMPDIR", ROOT / "build"))
    with tempfile.TemporaryDirectory(prefix="bios-gpt-", dir=temp_root) as temp:
        work = Path(temp)
        build = ROOT / "build"
        for device in ("virtio", "nvme"):
            run(work, build / "AETHER-system.raw", device,
                b"AETHER USER COMPOSITOR SERVICE READY", snapshot=True)
            print(f"BIOS {device}: desktop and VBE boot passed", flush=True)

        init, volume = work / "init.aex", work / "afs.raw"
        subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests/gpt_init.c", init, "init"],
                       check=True, stdout=subprocess.DEVNULL)
        afs.format_image(volume, 2 * 1024 * 1024)
        afs.put_file(volume, "init.aex", init)
        for device, other_device in (("nvme", "virtio"), ("virtio", "nvme")):
            disk, other = work / f"{device}.raw", work / f"{device}-other.raw"
            build_disk(build / "AETHER-UEFI.img", volume, disk)
            shutil.copyfile(volume, other)
            original, other_before = disk.read_bytes(), other.read_bytes()
            start, end = afs_extent(disk)
            for value, marker in ((1, b"AETHER GPT WRITE PASS"), (2, b"AETHER GPT REMOUNT PASS")):
                run(work, disk, device, marker, other, other_device)
                current = disk.read_bytes()
                assert current[:start] == original[:start] and current[end:] == original[end:]
                assert other.read_bytes() == other_before
                extract = work / "extract.afs"
                extract.write_bytes(current[start:end])
                afs.inspect_image(extract)
                assert read_file(extract, "saved.bin") == bytes((i * 17 + value) & 255 for i in range(8193))
            print(f"BIOS {device} with unrelated {other_device}: writes and remount passed", flush=True)

        disk, clone = work / "duplicate.raw", work / "clone.raw"
        build_disk(build / "AETHER-UEFI.img", volume, disk)
        copy_sparse(disk, clone)
        original = disk.read_bytes()
        run(work, disk, "nvme", b"AETHER AFS user session skipped: no supported block device",
            clone, rejected=True)
        assert disk.read_bytes() == original and clone.read_bytes() == original
        print("BIOS: duplicate disk identities rejected", flush=True)

        # Corrupt the primary and backup entry arrays independently.
        size = disk.stat().st_size
        for name, offset in (("primary", 2 * 512), ("backup", size - 33 * 512)):
            broken = work / f"{name}.raw"
            copy_sparse(disk, broken)
            with broken.open("r+b") as image:
                image.seek(offset)
                byte = image.read(1)
                image.seek(offset)
                image.write(bytes([byte[0] ^ 1]))
            run(work, broken, "virtio", b"Aether GPT bootstrap rejected", debug=True)
            print(f"BIOS: damaged {name} GPT rejected before kernel entry", flush=True)

        broken = work / "kernel-corrupt.raw"
        copy_sparse(disk, broken)
        with broken.open("r+b") as image:
            image.seek(2 * 512 + 32)
            bios_lba = struct.unpack("<Q", image.read(8))[0]
            payload_offset = int((build / "kernel-payload-offset.txt").read_text())
            kernel_size = (build / "kernel.bin").stat().st_size
            offset = bios_lba * 512 + 4096 + payload_offset + kernel_size - 1
            image.seek(offset)
            byte = image.read(1)
            image.seek(offset)
            image.write(bytes([byte[0] ^ 1]))
        run(work, broken, "virtio", b"AetherBoot: kernel image invalid or damaged", debug=True)
        print("BIOS: damaged embedded kernel rejected before kernel entry", flush=True)


if __name__ == "__main__":
    main()
