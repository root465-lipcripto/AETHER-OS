#!/usr/bin/env python3
"""Verify nested AFS transactions on either side of journal preparation."""
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
boot = runpy.run_path(str(ROOT / "scripts/test-afs-rename-qemu.py"))["boot"]


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="afs-path-fault-") as tmp:
        work = Path(tmp)
        payload = work / "payload"
        payload.write_bytes(b"payload")
        for phase in (3, 7):
            build = work / f"build-{phase}"
            subprocess.run([ROOT / "scripts/build-uefi.sh"], check=True, stdout=subprocess.DEVNULL,
                           env=dict(os.environ, AETHER_BUILD_DIR=str(build),
                                    AETHER_TEST_JOURNAL_FAIL=str(phase)))
            for operation in range(1, 6):
                source = work / f"fault-{phase}-{operation}.c"
                source.write_text(f'#define AETHER_PATH_FAULT_PHASE {phase}\n'
                                  f'#define AETHER_PATH_OPERATION {operation}\n'
                                  f'#include "{ROOT / "tests/afs_path_fault.c"}"\n')
                init = work / f"init-{phase}-{operation}.aex"
                subprocess.run([ROOT / "scripts/build-aex-c.sh", source, init, "init"],
                               check=True, stdout=subprocess.DEVNULL)
                for firmware in ("bios", "uefi"):
                    disk = work / f"{firmware}-{phase}-{operation}.afs"
                    afs.format_image(disk, 1024 * 1024)
                    afs.put_file(disk, "init.aex", init)
                    afs.make_dir(disk, "docs")
                    afs.make_dir(disk, "other")
                    afs.put_file(disk, "docs/source", payload)
                    if operation == 5:
                        afs.make_dir(disk, "docs/tree")
                        afs.make_dir(disk, "docs/tree/sub")
                        afs.put_file(disk, "docs/tree/sub/item", payload)
                    for _ in range(2):
                        boot(work, disk, firmware, b"AETHER PATH FAULT PASS", build,
                             b"AETHER PATH FAULT FAILED")
                        afs.inspect_image(disk)
                    print(f"{firmware}: operation {operation}, journal phase {phase} passed", flush=True)


if __name__ == "__main__":
    main()
