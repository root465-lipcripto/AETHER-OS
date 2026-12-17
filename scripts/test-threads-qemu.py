#!/usr/bin/env python3
"""Exercise shared user address spaces and guarded thread stacks in QEMU."""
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


def run(work, firmware, count):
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
            required = (b"AETHER THREAD JOIN OK", b"AETHER THREAD SURVIVED ROOT",
                        b"AETHER AFS user session ended", b"CPU vendor: ")
            if any(marker not in output for marker in required) or b"AETHER THREAD TEST FAILED" in output:
                raise AssertionError(f"{firmware}/{count}: {output[-4000:]!r}")
            assert output.index(required[0]) < output.index(required[1])
            if count > 1:
                scheduler = re.search(rb"AETHER SMP scheduler peak_running=(\d+) user_cpu_mask=([0-9a-f]+)", output)
                assert scheduler and int(scheduler[1]) >= 2 and int(scheduler[2], 16).bit_count() >= 2, output[-3000:]
            print(f"{firmware}: {count} CPUs, shared threads and lifetime verified", flush=True)
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait()
            proc.stdout.close()


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="threads-") as directory:
        work = Path(directory)
        image = work / "init.aex"
        subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests/aex-threads.c",
                        image, "init"], check=True)
        afs.format_image(work / "afs.raw", 1024 * 1024)
        afs.put_file(work / "afs.raw", "init.aex", image)
        for firmware in ("BIOS", "UEFI"):
            for count in (1, 2, 4, 8):
                run(work, firmware, count)


if __name__ == "__main__":
    main()
