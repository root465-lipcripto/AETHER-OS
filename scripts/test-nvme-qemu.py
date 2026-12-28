#!/usr/bin/env python3
"""Boot AFS on an emulated NVMe namespace and verify writes across reboots."""
import os
from pathlib import Path
import runpy
import selectors
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
guest_command = runpy.run_path(str(ROOT / "scripts/test-virtio-recovery.py"))["guest_command"]
read_file = runpy.run_path(str(ROOT / "scripts/test-storage-writes.py"))["read_file"]


def boot(work, disk, firmware, lba, marker, build=None, nsid=1, expect_failure=False,
         expect_storage_wake=False, expect_msix=True, expect_polling=False):
    command = guest_command(firmware, f"nvme-{lba}", build or ROOT / "build", work)
    command += ["-smp", "4", "-drive", f"if=none,id=ns,format=raw,file={disk}",
                "-device", "nvme,id=ctrl,serial=AETHERTEST",
                "-device", f"nvme-ns,drive=ns,bus=ctrl,nsid={nsid},logical_block_size={lba},physical_block_size={lba}"]
    process = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT)
    output = bytearray()
    try:
        with selectors.DefaultSelector() as selector:
            selector.register(process.stdout, selectors.EVENT_READ)
            deadline = time.monotonic() + 60
            while time.monotonic() < deadline and process.poll() is None:
                if not selector.select(0.5):
                    continue
                chunk = os.read(process.stdout.fileno(), 4096)
                if not chunk:
                    break
                output.extend(chunk)
                if expect_failure and marker in output:
                    assert b"AETHER AFS user session started" not in output
                    return
                if (b"AETHER NVME TEST FAILED" in output or b"AETHER ASYNC WRITE FAILED" in output or
                        b"AETHER NVME CONCURRENT FAILED" in output or
                        b"AETHER AFS user session skipped" in output):
                    break
                if marker in output:
                    assert b"AETHER NVMe model:" in output
                    assert f"LBA bytes={lba}".encode() in output
                    if expect_msix and (b"AETHER NVMe completion: MSI-X" not in output or
                                        b"AETHER NVMe MSI-X completion observed" not in output):
                        raise AssertionError(f"{firmware}: NVMe MSI-X completion was not observed")
                    if expect_polling and b"AETHER NVMe completion: polling" not in output:
                        raise AssertionError(f"{firmware}: NVMe polling fallback was not active")
                    if expect_storage_wake and b"AETHER NVMe storage task woken by MSI-X" not in output:
                        raise AssertionError(f"{firmware}: NVMe MSI-X did not wake a storage task")
                    return
        raise AssertionError(f"{firmware} {lba}: {output[-5000:]!r}")
    finally:
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        process.stdout.close()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="aether-nvme-", dir=ROOT / "build") as temp:
        work = Path(temp)
        init = work / "init.aex"
        subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests/nvme_init.c", init, "init"],
                       check=True, stdout=subprocess.DEVNULL)
        for firmware in ("bios", "uefi"):
            for lba in (512, 4096):
                disk = work / f"{firmware}-{lba}.raw"
                afs.format_image(disk, 2 * 1024 * 1024)
                afs.put_file(disk, "init.aex", init)
                for value, marker in ((2, b"AETHER NVME WRITE PASS"), (3, b"AETHER NVME REMOUNT PASS")):
                    boot(work, disk, firmware, lba, marker, expect_storage_wake=True)
                    afs.inspect_image(disk)
                    assert read_file(disk, "saved.bin") == bytes((i * 17 + value) & 255 for i in range(65536))
                print(f"{firmware} {lba}-byte LBA: write, read, flush and remount passed", flush=True)
        disk = work / "namespace-seven.raw"
        afs.format_image(disk, 2 * 1024 * 1024)
        afs.put_file(disk, "init.aex", init)
        boot(work, disk, "bios", 512, b"AETHER NVME WRITE PASS", nsid=7,
             expect_storage_wake=True)
        afs.inspect_image(disk)
        assert read_file(disk, "saved.bin") == bytes((i * 17 + 2) & 255 for i in range(65536))
        print("bios: active namespace ID 7 passed", flush=True)
        disk = work / "unsupported.raw"
        afs.format_image(disk, 2 * 1024 * 1024)
        boot(work, disk, "bios", 1024, b"AETHER NVMe initialization failed: namespace format",
             expect_failure=True)
        print("bios: unsupported 1024-byte LBA rejected", flush=True)
        # Exercise controller reset and journal replay on the NVMe path.
        for fault, phase in ((1, 0), (2, 0), (0, 5), (0, 7)):
            build = work / f"build-{fault}-{phase}"
            subprocess.run([ROOT / "scripts/build-uefi.sh"], check=True, stdout=subprocess.DEVNULL,
                           env=dict(os.environ, AETHER_BUILD_DIR=str(build),
                                    AETHER_TEST_NVME_FAULT=str(fault),
                                    AETHER_TEST_JOURNAL_FAIL=str(phase)))
            if fault == 2:
                source = work / "identity.c"
                source.write_text(f'#define NVME_CHANGED 1\n#include "{ROOT / "tests/nvme_fault_init.c"}"\n')
                marker = b"AETHER NVME IDENTITY PASS"
            elif fault == 1:
                source = ROOT / "tests/nvme_fault_init.c"
                marker = b"AETHER NVME RECOVERY PASS"
            else:
                source = work / f"journal-{phase}.c"
                source.write_text(f'#define TEST_PHASE {phase}\n#include "{ROOT / "tests/journal_fault_init.c"}"\n')
                marker = b"AETHER JOURNAL FAULT PASS"
            program = work / f"fault-{fault}-{phase}.aex"
            subprocess.run([ROOT / "scripts/build-aex-c.sh", source, program, "init"],
                           check=True, stdout=subprocess.DEVNULL)
            payload = work / "payload"
            payload.write_bytes(bytes((i * 13) & 255 for i in range(8193)))
            for firmware in ("bios", "uefi"):
                disk = work / f"fault-{fault}-{phase}-{firmware}.raw"
                afs.format_image(disk, 2 * 1024 * 1024)
                afs.put_file(disk, "init.aex", program)
                afs.put_file(disk, "payload.bin", payload)
                boot(work, disk, firmware, 4096, marker, build)
                afs.inspect_image(disk)
                expected = 0 if fault == 2 else 2
                assert read_file(disk, "payload.bin") == bytes((i * 13 + expected) & 255 for i in range(8193))
                print(f"{firmware}: NVMe fault {fault}, journal phase {phase} passed", flush=True)
        build = work / "build-delay"
        subprocess.run([ROOT / "scripts/build-uefi.sh"], check=True, stdout=subprocess.DEVNULL,
                       env=dict(os.environ, AETHER_BUILD_DIR=str(build), AETHER_TEST_NVME_DELAY="1"))
        reader, concurrent, payload = (work / name for name in ("reader.aex", "concurrent.aex", "data"))
        for source, dest, name in (("storage_wait_reader.c", reader, "reader"),
                                   ("nvme_concurrent_init.c", concurrent, "init")):
            subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests" / source, dest, name],
                           check=True, stdout=subprocess.DEVNULL)
        payload.write_bytes(bytes((i * 13 + (i // 4096) * 29 + 7) & 255 for i in range(8192)))
        for firmware in ("bios", "uefi"):
            disk = work / f"concurrent-{firmware}.raw"
            afs.format_image(disk, 2 * 1024 * 1024)
            for name, path in (("init.aex", concurrent), ("reader", reader), ("payload.bin", payload)):
                afs.put_file(disk, name, path)
            boot(work, disk, firmware, 4096, b"AETHER NVME CONCURRENT PASS", build,
                 expect_msix=False)
            afs.inspect_image(disk)
            print(f"{firmware}: delayed NVMe read and concurrent executable load passed", flush=True)
        build = work / "build-polling"
        subprocess.run([ROOT / "scripts/build-uefi.sh"], check=True, stdout=subprocess.DEVNULL,
                       env=dict(os.environ, AETHER_BUILD_DIR=str(build), AETHER_TEST_NVME_NO_MSIX="1"))
        for firmware in ("bios", "uefi"):
            disk = work / f"polling-{firmware}.raw"
            afs.format_image(disk, 2 * 1024 * 1024)
            afs.put_file(disk, "init.aex", init)
            boot(work, disk, firmware, 512, b"AETHER NVME WRITE PASS", build,
                 expect_msix=False, expect_polling=True)
            afs.inspect_image(disk)
            print(f"{firmware}: forced NVMe polling fallback passed", flush=True)
