#!/usr/bin/env python3
"""Exercise every AFS journal phase, detached publication and torn superblocks."""
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile
import time
import zlib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
helpers = runpy.run_path(str(ROOT / "scripts/test-storage-writes.py"))
run, pattern, read_file = (helpers[k] for k in ("run", "pattern", "read_file"))
guest_command = runpy.run_path(str(ROOT / "scripts/test-virtio-recovery.py"))["guest_command"]


def build(path, fail=0, hold=0):
    subprocess.run([ROOT / "scripts/build-uefi.sh"], check=True, stdout=subprocess.DEVNULL,
                   env=dict(os.environ, AETHER_BUILD_DIR=str(path),
                            AETHER_TEST_JOURNAL_FAIL=str(fail), AETHER_TEST_JOURNAL_HOLD=str(hold)))


def program(work, source, name, prefix=""):
    source = ROOT / "tests" / source
    if prefix:
        wrapper = work / (name + "-wrapper.c")
        wrapper.write_text(prefix + f'\n#include "{source}"\n')
        source = wrapper
    output = work / (name + ".aex")
    subprocess.run([ROOT / "scripts/build-aex-c.sh", source, output, name],
                   check=True, stdout=subprocess.DEVNULL)
    return output


def disk_image(work, label, init, worker=None):
    disk = work / (label + ".raw")
    afs.format_image(disk, 1024 * 1024)
    afs.put_file(disk, "init.aex", init)
    payload = work / "payload"
    payload.write_bytes(pattern(8193, 0))
    afs.put_file(disk, "payload.bin", payload)
    if worker:
        afs.put_file(disk, "worker", worker)
    return disk


def boot(work, disk, image, firmware, device, marker):
    option = {"modern": "disable-legacy=on", "no-msix": "disable-legacy=on,vectors=0"}[device]
    command = guest_command(firmware, device, image, work)
    command += ["-smp", "4", "-drive", f"if=none,id=afs,format=raw,file={disk}",
                "-device", f"virtio-blk-pci,drive=afs,{option}"]
    run(command, marker)
    afs.inspect_image(disk)


def crash_at(work, disk, image, firmware, phase):
    original = disk.read_bytes()
    size = afs.BLOCK_SIZE
    journal = int.from_bytes(original[112:120], "little")
    inode = int.from_bytes(original[40:48], "little")

    def header(block):
        data = bytearray(block)
        checksum = int.from_bytes(data[afs.JOURNAL_HEADER_CRC_OFFSET:
                                       afs.JOURNAL_HEADER_CRC_OFFSET + 4], "little")
        data[afs.JOURNAL_HEADER_CRC_OFFSET:afs.JOURNAL_HEADER_CRC_OFFSET + 4] = bytes(4)
        if data[:8] != b"AFSJNL1\0" or zlib.crc32(data) & 0xffffffff != checksum:
            return (0, 0)
        return (int.from_bytes(data[16:24], "little"), int.from_bytes(data[12:16], "little"))

    def reached(data):
        headers = [header(data[(journal+i)*size:(journal+i+1)*size]) for i in range(2)]
        if phase == 5:
            return (1, 1) in headers
        if phase == 7:
            return data[inode*size:(inode+1)*size] != original[inode*size:(inode+1)*size]
        if phase == 9:
            return (1, 0) in headers
        return headers.count((1, 0)) == 2

    command = guest_command(firmware, "modern", image, work)
    command += ["-smp", "4", "-drive", f"if=none,id=afs,format=raw,file={disk}",
                "-device", "virtio-blk-pci,drive=afs,disable-legacy=on"]
    log = work / "crash-serial.log"
    with log.open("wb") as out:
        process = subprocess.Popen(command, stdout=out, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 30
            while time.monotonic() < deadline and process.poll() is None:
                if reached(disk.read_bytes()):
                    process.kill()
                    process.wait()
                    return
                time.sleep(0.01)
            raise AssertionError(f"phase {phase} not observed: {log.read_bytes()[-2000:]!r}")
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()


def main():
    selected = set(sys.argv[1:] or ("fault", "detach", "torn", "crash", "exit"))
    if selected - {"fault", "detach", "torn", "crash", "exit"}:
        raise SystemExit("usage: test-journal-async.py [fault] [detach] [torn] [crash] [exit]")
    base = ROOT / "build"
    base.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=base, prefix="journal-async-") as tmp:
        work = Path(tmp)
        worker = program(work, "storage_write_worker.c", "worker")
        if "fault" in selected:
            for phase in range(1, 13):
                image = base / f"journal-fail-{phase}"
                build(image, fail=phase)
                init = program(work, "journal_fault_init.c", f"fault{phase}",
                               f"#define TEST_PHASE {phase}")
                for firmware in ("bios", "uefi"):
                    for device in ("modern", "no-msix"):
                        label = f"fault-{phase}-{firmware}-{device}"
                        disk = disk_image(work, label, init)
                        boot(work, disk, image, firmware, device, b"AETHER JOURNAL FAULT PASS")
                        assert read_file(disk, "payload.bin") == pattern(8193, 2)
                        print(label, "passed", flush=True)
        if "detach" in selected:
            init = program(work, "journal_detach_init.c", "detach")
            # Prepared header, first home block, first clean header and final
            # clean header each exercise a different publication boundary.
            for phase in (5, 7, 9, 11):
                image = base / f"journal-hold-{phase}"
                build(image, hold=phase)
                for firmware in ("bios", "uefi"):
                    for device in ("modern", "no-msix"):
                        label = f"detach-{phase}-{firmware}-{device}"
                        disk = disk_image(work, label, init, worker)
                        boot(work, disk, image, firmware, device, b"AETHER JOURNAL DETACH PASS")
                        assert read_file(disk, "payload.bin") == pattern(8193, 1)
                        print(label, "passed", flush=True)
        if "torn" in selected:
            image = base / "journal-replay"
            build(image)
            init = program(work, "journal_replay_init.c", "replay")
            for firmware in ("bios", "uefi"):
                label = "torn-primary-" + firmware
                disk = disk_image(work, label, init)
                data = bytearray(disk.read_bytes())
                size = afs.BLOCK_SIZE
                journal = int.from_bytes(data[112:120], "little")
                headers = [data[(journal+i)*size:(journal+i+1)*size] for i in range(2)]
                sequence = max(int.from_bytes(h[16:24], "little") for h in headers) + 1
                payload = bytes(data[:size])
                slot = sequence & 1
                data[(journal+2)*size:(journal+3)*size] = payload
                data[(journal+slot)*size:(journal+slot+1)*size] = afs.make_journal_header(
                    sequence, 1, [(0, payload)])
                data[64] ^= 0x40
                disk.write_bytes(data)
                boot(work, disk, image, firmware, "modern", b"AETHER JOURNAL REPLAY PASS")
                assert read_file(disk, "payload.bin") == pattern(8193, 0)
                print(label, "passed", flush=True)
        if "crash" in selected:
            init = program(work, "journal_crash_init.c", "crash")
            clean = base / "journal-crash-clean"
            build(clean)
            for phase in (5, 7, 9, 11):
                image = base / f"journal-crash-hold-{phase}"
                build(image, hold=phase)
                for firmware in ("bios", "uefi"):
                    label = f"crash-{phase}-{firmware}"
                    disk = disk_image(work, label, init)
                    crash_at(work, disk, image, firmware, phase)
                    boot(work, disk, clean, firmware, "modern", b"AETHER JOURNAL CRASH RECOVERED")
                    assert read_file(disk, "payload.bin") == pattern(8193, 1)
                    print(label, "passed", flush=True)
        if "exit" in selected:
            init = program(work, "journal_detach_exit_init.c", "last")
            image = base / "journal-last-task"
            build(image, hold=5)
            for firmware in ("bios", "uefi"):
                label = "last-task-" + firmware
                disk = disk_image(work, label, init, worker)
                boot(work, disk, image, firmware, "modern", b"AETHER AFS user session ended")
                assert read_file(disk, "payload.bin") == pattern(8193, 1)
                print(label, "passed", flush=True)


if __name__ == "__main__":
    main()
