#!/usr/bin/env python3
"""Check task-local storage waits, IRQs, cancellation and AFS changes."""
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


def run(command, mode, irq):
    with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as proc:
        output = bytearray()
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(proc.stdout, selectors.EVENT_READ)
                deadline = time.monotonic() + 45
                while time.monotonic() < deadline:
                    for key, _ in selector.select(1):
                        part = os.read(key.fd, 4096)
                        if not part:
                            raise RuntimeError(output[-4000:])
                        output.extend(part)
                    if b"AETHER STORAGE WAIT FAILED" in output:
                        raise AssertionError(output[-4000:])
                    marker = {"normal": b"AETHER STORAGE READER PASS",
                              "delayed": b"AETHER STORAGE WAIT PASS",
                              "error": b"AETHER STORAGE ERROR RECOVERY PASS"}[mode]
                    if marker in output:
                        if mode == "delayed":
                            assert b"AETHER OTHER TASK RAN WHILE STORAGE BLOCKED" in output, output[-4000:]
                            assert b"AETHER CONCURRENT STORAGE READS PASS" in output, output[-4000:]
                        if mode == "normal":
                            assert (b"AETHER storage task woken by MSI-X" in output) == irq, output[-4000:]
                        return
                raise TimeoutError(output[-4000:])
        finally:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()


def main():
    selected = set(sys.argv[1:] or ("normal", "delayed", "error"))
    if selected - {"normal", "delayed", "error"}:
        raise SystemExit("usage: test-storage-wait.py [normal] [delayed] [error]")
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="storage-wait-") as tmp:
        work = Path(tmp)
        reader, init, gated, error, payload = (work / name for name in
            ("reader.aex", "init.aex", "gated.aex", "error.aex", "payload.bin"))
        for source, output, name in (("storage_wait_reader.c", reader, "reader"),
                                     ("storage_wait_gated.c", gated, "gated"),
                                     ("storage_wait_error.c", error, "error"),
                                     ("storage_wait_init.c", init, "init")):
            subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests" / source, output, name],
                           check=True, stdout=subprocess.DEVNULL)
        payload.write_bytes(bytes((i * 13 + (i // 4096) * 29 + 7) & 255 for i in range(8192)))
        for mode, flag in (("normal", 0), ("delayed", 1), ("error", 2)):
            if mode not in selected:
                continue
            build = ROOT / f"build/storage-wait-{mode}"
            env = dict(os.environ, AETHER_BUILD_DIR=str(build), AETHER_TEST_STORAGE_WAIT=str(flag))
            subprocess.run([ROOT / "scripts/build-uefi.sh"], env=env, check=True, stdout=subprocess.DEVNULL)
            for firmware in ("bios", "uefi"):
                for cpus in (1, 4):
                    for device, option, irq in (("modern", "disable-legacy=on", True),
                                              ("no-msix", "disable-legacy=on,vectors=0", False),
                                              ("legacy", "disable-modern=on", False)):
                        if mode == "error" and (cpus != 1 or device == "legacy"):
                            continue
                        disk = work / f"{mode}-{firmware}-{cpus}-{device}.raw"
                        afs.format_image(disk, 1024 * 1024)
                        afs.put_file(disk, "init.aex", {"normal": reader, "delayed": init,
                                                         "error": error}[mode])
                        afs.put_file(disk, "reader", reader)
                        afs.put_file(disk, "gated", gated)
                        afs.put_file(disk, "payload.bin", payload)
                        command = guest_command(firmware, device, build, work)
                        command += ["-smp", str(cpus), "-drive", f"if=none,id=afs,format=raw,file={disk}",
                                    "-device", f"virtio-blk-pci,drive=afs,{option}"]
                        run(command, mode, irq)
                        afs.inspect_image(disk)
                        print(f"{mode} {firmware} {cpus} CPU {device} passed",
                              flush=True)


if __name__ == "__main__":
    main()
