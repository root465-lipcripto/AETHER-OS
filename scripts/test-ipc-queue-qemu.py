#!/usr/bin/env python3
from __future__ import annotations

import os
from pathlib import Path
import selectors
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import afs  # noqa: E402


def main() -> None:
    with tempfile.TemporaryDirectory(prefix="ipc-queue-", dir=ROOT / "build") as tmp:
        work = Path(tmp)
        for source, output in (("tests/ipc_queue_driver.c", "driver.aex"),
                               ("tests/ipc_queue_worker.c", "worker.aex")):
            subprocess.run([str(ROOT / "scripts/build-aex-c.sh"), str(ROOT / source),
                str(work / output), output], check=True)
        obj, code, data, init = (work / n for n in ("init.o", "init.code", "init.data", "init.aex"))
        subprocess.run(["as", "--64", "-o", obj, ROOT / "examples/init.S"], check=True)
        for section, target in ((".text", code), (".data", data)):
            subprocess.run(["objcopy", "-O", "binary", f"--only-section={section}", obj, target], check=True)
        subprocess.run([sys.executable, ROOT / "tools/aex.py", "pack", init, "--code", code,
            "--data", data, "--bss-size", "0", "--stack-pages", "2"], check=True)
        (work / "services.cfg").write_text("supervisor\n")
        image = work / "afs.raw"
        afs.format_image(image, 2 * 1024 * 1024)
        for name, source in (("init.aex", init), ("services.cfg", work / "services.cfg"),
                ("supervisor", work / "driver.aex"), ("queue-worker", work / "worker.aex")):
            afs.put_file(image, name, source)
        command = [os.environ.get("AETHER_QEMU", "qemu-system-x86_64"), "-machine", "pc", "-cpu",
            os.environ.get("AETHER_QEMU_CPU", "qemu64"), "-m", "256M", "-drive",
            f"format=raw,file={ROOT / 'build/AETHER.img'},if=ide", "-drive",
            f"if=none,id=afs0,format=raw,file={image}", "-device",
            "virtio-blk-pci,drive=afs0,disable-modern=on", "-display", "none", "-serial", "stdio",
            "-monitor", "none", "-no-reboot", "-no-shutdown"]
        proc = subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT)
        output = bytearray()
        try:
            assert proc.stdout is not None
            with selectors.DefaultSelector() as selector:
                selector.register(proc.stdout, selectors.EVENT_READ)
                deadline = time.monotonic() + 30
                while time.monotonic() < deadline and proc.poll() is None:
                    if not selector.select(timeout=0.3): continue
                    chunk = os.read(proc.stdout.fileno(), 4096)
                    if not chunk: break
                    output.extend(chunk)
                    if b"AETHER IPC QUEUE FAILED" in output:
                        raise AssertionError(output[-3000:].decode(errors="replace"))
                    if b"AETHER IPC QUEUE PASSED" in output:
                        print("IPC FIFO, backpressure, wake, revocation and exit checks passed in QEMU")
                        return
            raise AssertionError(f"IPC queue test did not finish: {output[-3000:]!r}")
        finally:
            if proc.poll() is None:
                proc.terminate()
                try: proc.wait(timeout=3)
                except subprocess.TimeoutExpired: proc.kill(); proc.wait()
            if proc.stdout: proc.stdout.close()


if __name__ == "__main__":
    main()
