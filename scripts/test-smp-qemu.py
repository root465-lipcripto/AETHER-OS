#!/usr/bin/env python3
"""Verify real application processor startup under BIOS and UEFI QEMU."""
import os
from pathlib import Path
import re
import selectors
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs  # noqa: E402


def make_test_disk(work, fixture="preempt"):
    images = []
    for name, source in (("init.aex", f"tests/aex-{fixture}-parent.S"),
                         ("burn", f"tests/aex-{fixture}-child.S")):
        obj, code, data, image = (work / (name + suffix)
                                  for suffix in (".o", ".code", ".data", ".aex"))
        subprocess.run(["as", "--64", "-o", obj, ROOT / source], check=True)
        for section, target in ((".text", code), (".data", data)):
            subprocess.run(["objcopy", "-O", "binary", f"--only-section={section}", obj, target],
                           check=True)
        subprocess.run([sys.executable, ROOT / "tools/aex.py", "pack", image,
                        "--code", code, "--data", data, "--bss-size", "0",
                        "--stack-pages", "2"], check=True)
        images.append((name, image))
    disk = work / "afs.raw"
    afs.format_image(disk, 1024 * 1024)
    for name, image in images:
        afs.put_file(disk, name, image)



def run(work, firmware, count, fixture="preempt"):
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    cpu = os.environ.get("AETHER_QEMU_CPU", "qemu64")
    command = [qemu, "-machine", "pc" if firmware == "BIOS" else "q35",
               "-cpu", cpu, "-smp", str(count), "-m", "256M", "-display", "none",
               "-serial", "stdio", "-monitor", "none", "-no-reboot", "-no-shutdown"]
    if firmware == "UEFI":
        code = os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd")
        variables = os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd")
        dest = work / f"vars-{count}.fd"
        shutil.copyfile(variables, dest)
        command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                    "-drive", f"if=pflash,unit=1,format=raw,file={dest}"]
    image = ROOT / "build" / ("AETHER.img" if firmware == "BIOS" else "AETHER-UEFI.img")
    command += ["-drive", f"format=raw,snapshot=on,file={image},if=ide"]
    if count > 1:
        command += ["-drive", f"if=none,id=afs0,format=raw,snapshot=on,file={work / 'afs.raw'}",
                    "-device", "virtio-blk-pci,drive=afs0,disable-modern=on"]
    with (work / f"{firmware}-{count}.stderr").open("wb") as errors:
        proc = subprocess.Popen(command, stdin=subprocess.DEVNULL,
                                stdout=subprocess.PIPE, stderr=errors)
        output = bytearray()
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(proc.stdout, selectors.EVENT_READ)
                deadline = time.monotonic() + 90
                while time.monotonic() < deadline and proc.poll() is None:
                    if not selector.select(0.5):
                        continue
                    chunk = os.read(proc.stdout.fileno(), 4096)
                    if not chunk:
                        break
                    output.extend(chunk)
                    if b"CPU vendor: " in output:
                        break
            if b"CPU vendor: " not in output:
                raise AssertionError(f"{firmware}/{count}: boot failed: {output[-2500:]!r}")
            entries = re.findall(rb"AETHER SMP AP id=(\d+) stack=([0-9a-f]+) cr3=([0-9a-f]+) ticks=(\d+) ist=([0-9a-f]+)", output)
            if count == 1:
                assert not entries and b"AETHER SMP online=" not in output, output[-2000:]
            else:
                summary = re.search(rb"AETHER SMP online=(\d+) attempted=(\d+) failed=(\d+) "
                                    rb"unsupported=(\d+) work_verified=(\d+) work_failed=(\d+) trampoline=ready", output)
                assert summary and tuple(map(int, summary.groups())) == (count, count - 1, 0, 0, count - 1, 0), output[-2500:]
                assert len(entries) == count - 1, entries
                ids = {int(entry[0]) for entry in entries}
                stacks = {int(entry[1], 16) for entry in entries}
                roots = {int(entry[2], 16) for entry in entries}
                assert all(int(entry[3]) >= 2 for entry in entries), entries
                assert all(0 < int(entry[4], 16) - int(entry[1], 16) < 32768
                           and int(entry[4], 16) - int(entry[1], 16) > 16000
                           for entry in entries), entries
                assert ids == set(range(1, count)), ids
                assert len(stacks) == count - 1 and all(s % 16 == 0 for s in stacks), stacks
                assert len(roots) == 1 and next(iter(roots)) % 4096 == 0, roots
            assert b"Kernel heap self-test: PASS" in output, output[-2000:]
            if count > 1:
                assert b"AETHER timer: LAPIC periodic count=" in output, output[-2000:]
                assert b"AETHER AFS user session ended" in output, output[-2000:]
                if fixture == "fault":
                    assert b"AETHER FAULT ISOLATED" in output, output[-2500:]
                elif fixture == "terminate":
                    assert b"AETHER REMOTE TERMINATION OK" in output, output[-2500:]
                    assert re.search(rb"remote_terminations=[1-9]\d*", output), output[-2500:]
                else:
                    assert b"AETHER PARENT WAIT OK" in output, output[-2000:]
                    assert output.index(b"AETHER CHILD DONE") < output.index(b"AETHER PARENT DONE"), output[-2000:]
                    scheduler = re.search(rb"AETHER SMP scheduler peak_running=(\d+) user_cpu_mask=([0-9a-f]+)", output)
                    assert scheduler, output[-2500:]
                    peak, mask = int(scheduler[1]), int(scheduler[2], 16)
                    assert peak >= 2 and mask.bit_count() >= 2 and mask < (1 << count), (peak, mask, output[-2500:])
            print(f"{firmware}: {count} virtual CPUs, {len(entries)} secondary CPUs verified"
                  + (f" ({fixture})" if fixture != "preempt" else ""), flush=True)
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
            proc.stdout.close()


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="smp-") as directory:
        make_test_disk(Path(directory))
        for firmware in ("BIOS", "UEFI"):
            for count in (1, 2, 4, 8):
                run(Path(directory), firmware, count)
        for fixture in ("fault", "terminate"):
            fixture_work = Path(directory) / fixture
            fixture_work.mkdir()
            make_test_disk(fixture_work, fixture)
            for firmware in ("BIOS", "UEFI"):
                run(fixture_work, firmware, 4, fixture=fixture)
