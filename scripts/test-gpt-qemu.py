#!/usr/bin/env python3
"""Check GPT AFS isolation and remount on disposable QEMU disks."""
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
import gpt
guest_command = runpy.run_path(str(ROOT / "scripts/test-virtio-recovery.py"))["guest_command"]
read_file = runpy.run_path(str(ROOT / "scripts/test-storage-writes.py"))["read_file"]


def run(command, marker):
    process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT)
    output = bytearray()
    try:
        with selectors.DefaultSelector() as selector:
            selector.register(process.stdout, selectors.EVENT_READ)
            deadline = time.monotonic() + 60
            while time.monotonic() < deadline:
                if not selector.select(0.5):
                    continue
                chunk = os.read(process.stdout.fileno(), 4096)
                if not chunk:
                    break
                output.extend(chunk)
                if b"AETHER GPT FAILED" in output or b"AETHER NVME TEST FAILED" in output:
                    break
                if marker in output:
                    return
        raise AssertionError(output[-5000:])
    finally:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        process.stdout.close()


def main():
    with tempfile.TemporaryDirectory(prefix="gpt-", dir=ROOT / "build") as tmp:
        work = Path(tmp)
        init, source, other = (work / name for name in ("init.aex", "afs.raw", "other.raw"))
        subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests/gpt_init.c", init, "init"],
                       check=True, stdout=subprocess.DEVNULL)
        afs.format_image(source, 2 * 1024 * 1024)
        afs.put_file(source, "init.aex", init)
        other.write_bytes(bytes((i * 31 + 19) & 255 for i in range(65536)))
        for firmware in ("bios", "uefi"):
            for device, logical in (("virtio", 512), ("nvme", 512), ("nvme", 4096)):
                disk = work / f"{firmware}-{device}-{logical}.raw"
                gpt.create_image(source, disk, logical, other)
                original = disk.read_bytes()
                start, end = 1024 * 1024, 1024 * 1024 + source.stat().st_size
                def command(readonly=False):
                    cmd = guest_command(firmware, disk.stem, ROOT / "build", work)
                    mode = ",readonly=on" if readonly else ""
                    cmd += ["-smp", "4", "-drive", f"if=none,id=vol,format=raw,file={disk}{mode}"]
                    if device == "nvme":
                        cmd += ["-device", "nvme,id=ctrl,serial=AETHERGPT",
                                "-device", f"nvme-ns,drive=vol,bus=ctrl,logical_block_size={logical},physical_block_size={logical}"]
                    else:
                        cmd += ["-device", "virtio-blk-pci,drive=vol,disable-legacy=on"]
                    return cmd
                for value, marker in ((1, b"AETHER GPT WRITE PASS"), (2, b"AETHER GPT REMOUNT PASS")):
                    run(command(), marker)
                    current = disk.read_bytes()
                    assert current[:start] == original[:start] and current[end:] == original[end:]
                    extract = work / "extract.raw"
                    extract.write_bytes(current[start:end])
                    afs.inspect_image(extract)
                    assert read_file(extract, "saved.bin") == bytes((i*17+value)&255 for i in range(8193))
                # Firmware can repair one GPT copy from the other. Damage both
                # copies and expose the test disk read-only during this boot.
                corrupt = bytearray(original)
                corrupt[2 * logical + 3] ^= 1
                corrupt[-2 * logical + 3] ^= 1
                disk.write_bytes(corrupt)
                run(command(True), b"AETHER block volume layout rejected")
                assert disk.read_bytes() == corrupt
                print(f"{firmware} {device} {logical}: isolation, remount and corruption rejection passed", flush=True)
        for fault in (1, 2):
            build = work / f"fault-build-{fault}"
            subprocess.run([ROOT / "scripts/build-uefi.sh"], check=True, stdout=subprocess.DEVNULL,
                           env=dict(os.environ, AETHER_BUILD_DIR=str(build),
                                    AETHER_TEST_NVME_FAULT=str(fault)))
            program = ROOT / "tests/nvme_fault_init.c"
            if fault == 2:
                program = work / "changed.c"
                program.write_text(f'#define NVME_CHANGED 1\n#include "{ROOT / "tests/nvme_fault_init.c"}"\n')
            fault_init = work / f"fault-init-{fault}.aex"
            subprocess.run([ROOT / "scripts/build-aex-c.sh", program, fault_init, "init"],
                           check=True, stdout=subprocess.DEVNULL)
            payload = work / "payload"
            payload.write_bytes(bytes((i*13)&255 for i in range(8193)))
            fault_source = work / f"fault-afs-{fault}.raw"
            afs.format_image(fault_source, 2 * 1024 * 1024)
            afs.put_file(fault_source, "init.aex", fault_init)
            afs.put_file(fault_source, "payload.bin", payload)
            for firmware in ("bios", "uefi"):
                disk = work / f"recovery-{fault}-{firmware}.raw"
                gpt.create_image(fault_source, disk, 4096, other)
                original = disk.read_bytes()
                cmd = guest_command(firmware, disk.stem, build, work)
                cmd += ["-smp", "4", "-drive", f"if=none,id=ns,format=raw,file={disk}",
                        "-device", "nvme,id=ctrl,serial=AETHERGPT",
                        "-device", "nvme-ns,drive=ns,bus=ctrl,logical_block_size=4096,physical_block_size=4096"]
                run(cmd, b"AETHER NVME RECOVERY PASS" if fault == 1 else b"AETHER NVME IDENTITY PASS")
                current = disk.read_bytes()
                start, end = 1024 * 1024, 1024 * 1024 + fault_source.stat().st_size
                assert current[:start] == original[:start] and current[end:] == original[end:]
                extract = work / "extract.raw"
                extract.write_bytes(current[start:end])
                afs.inspect_image(extract)
                assert read_file(extract, "payload.bin") == bytes((i*13+(2 if fault == 1 else 0))&255 for i in range(8193))
                print(f"{firmware}: partition recovery fault {fault} passed", flush=True)


if __name__ == "__main__":
    main()
