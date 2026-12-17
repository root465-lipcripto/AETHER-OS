"""Run an AFS-backed user fixture on BIOS/UEFI QEMU and check serial evidence."""
import os
from pathlib import Path
import re
import selectors
import shutil
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]


def run(work, firmware, count, markers, label, *, require_parallel=True):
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
    command += ["-drive", f"format=raw,snapshot=on,file={image},if=ide",
                "-drive", f"if=none,id=afs0,format=raw,snapshot=on,file={work / 'afs.raw'}",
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
            required = (*markers, b"AETHER AFS user session ended", b"CPU vendor: ")
            if any(marker not in output for marker in required) or b"AETHER USER TEST FAILED" in output:
                raise AssertionError(f"{firmware}/{count}: {output[-4000:]!r}")
            assert all(output.index(a) < output.index(b) for a, b in zip(required, required[1:]))
            if count > 1:
                assert f"AETHER SMP online={count} ".encode() in output, output[-3000:]
            if count > 1 and require_parallel:
                scheduler = re.search(rb"AETHER SMP scheduler peak_running=(\d+) user_cpu_mask=([0-9a-f]+)", output)
                assert scheduler and int(scheduler[1]) >= 2 and int(scheduler[2], 16).bit_count() >= 2, output[-3000:]
            print(f"{firmware}: {count} CPUs, {label} verified", flush=True)
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
            proc.stdout.close()
