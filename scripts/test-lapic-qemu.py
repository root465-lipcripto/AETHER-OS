#!/usr/bin/env python3
"""Exercise LAPIC preemption and the PIC fallback with isolated QEMU disks."""
import os
from pathlib import Path
import selectors
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs  # noqa: E402

def pack(work, source, name):
    obj, code, data, image = (work / (name + suffix) for suffix in (".o", ".code", ".data", ".aex"))
    subprocess.run(["as", "--64", "-o", obj, ROOT / source], check=True)
    for section, target in ((".text", code), (".data", data)):
        subprocess.run(["objcopy", "-O", "binary", f"--only-section={section}", obj, target], check=True)
    subprocess.run([sys.executable, ROOT / "tools/aex.py", "pack", image, "--code", code,
                    "--data", data, "--bss-size", "0", "--stack-pages", "2"], check=True)
    return image

def run(work, firmware, fallback, masked=False):
    qemu = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")
    cpu = os.environ.get("AETHER_QEMU_CPU", "qemu64")
    if masked:
        cpu += ",-apic"
    command = [qemu, "-machine", "pc" if firmware == "BIOS" else "q35", "-cpu", cpu,
               "-m", "256M", "-display", "none", "-serial", "stdio", "-monitor", "none",
               "-no-reboot", "-no-shutdown"]
    if firmware == "UEFI":
        code = os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd")
        variables = os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd")
        dest = work / ("vars-pic.fd" if fallback else "vars-lapic.fd")
        shutil.copyfile(variables, dest)
        command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                    "-drive", f"if=pflash,unit=1,format=raw,file={dest}"]
    image_dir = work / "pic-build" if fallback and not masked else ROOT / "build"
    boot = image_dir / ("AETHER.img" if firmware == "BIOS" else "AETHER-UEFI.img")
    command += ["-drive", f"format=raw,snapshot=on,file={boot},if=ide", "-drive",
                f"if=none,id=afs0,format=raw,snapshot=on,file={work / 'afs.raw'}",
                "-device", "virtio-blk-pci,drive=afs0,disable-modern=on"]
    proc = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT)
    output = bytearray()
    try:
        with selectors.DefaultSelector() as selector:
            selector.register(proc.stdout, selectors.EVENT_READ)
            deadline = time.monotonic() + 50
            while time.monotonic() < deadline and proc.poll() is None:
                if not selector.select(0.5):
                    continue
                chunk = os.read(proc.stdout.fileno(), 4096)
                if not chunk:
                    break
                output.extend(chunk)
                if b"AETHER PARENT WAIT OK" in output:
                    expected = b"AETHER timer: PIT fallback" if fallback else b"AETHER timer: LAPIC periodic count="
                    assert expected in output, output[-2500:]
                    external = (b"AETHER external interrupts: PIC fallback" if fallback
                                else b"AETHER external interrupts: I/O APIC")
                    assert external in output, output[-2500:]
                    assert output.index(b"AETHER CHILD DONE") < output.index(b"AETHER PARENT DONE"), output[-2500:]
                    print(f"{firmware} {'PIC fallback' if fallback else 'LAPIC'}: preemption passed")
                    return
        raise AssertionError(f"{firmware} fallback={fallback}: {output[-2500:]!r}")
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
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="lapic-") as directory:
        work = Path(directory)
        parent = pack(work, "tests/aex-preempt-parent.S", "parent")
        child = pack(work, "tests/aex-preempt-child.S", "child")
        image = work / "afs.raw"
        afs.format_image(image, 1024 * 1024)
        afs.put_file(image, "init.aex", parent)
        afs.put_file(image, "burn", child)
        # OVMF itself needs an APIC on some QEMU configurations. Force the
        # kernel's PIC path in a separate image while keeping firmware intact.
        env = dict(os.environ, AETHER_BUILD_DIR=str(work / "pic-build"), AETHER_FORCE_PIC="1")
        subprocess.run([str(ROOT / "scripts/build-uefi.sh")], env=env, check=True)
        for firmware in ("BIOS", "UEFI"):
            for fallback in (False, True):
                run(work, firmware, fallback)
        run(work, "BIOS", True, masked=True)
