#!/usr/bin/env python3
"""Verify journaled deletion, permissions and remount on BIOS and UEFI."""
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
helpers = runpy.run_path(str(ROOT / "scripts/test-afs-rename-qemu.py"))
boot, read_file = helpers["boot"], helpers["read_file"]


def build_program(source, output):
    subprocess.run([ROOT / "scripts/build-aex-c.sh", source, output, output.stem],
                   check=True, stdout=subprocess.DEVNULL)


def main():
    faults = sys.argv[1:] == ["--fault"]
    if sys.argv[1:] and not faults:
        raise SystemExit("usage: test-afs-delete-qemu.py [--fault]")
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="afs-delete-") as tmp:
        work = Path(tmp)
        payload, empty = work / "payload", work / "empty"
        payload.write_bytes(b"payload")
        empty.write_bytes(b"")
        build_program(ROOT / "tests/afs_delete_denied.c", work / "deny.aex")
        for phase in ((3, 7) if faults else (0,)):
            build = ROOT / "build"
            source = ROOT / "tests/afs_delete_init.c"
            if phase:
                build = work / f"build-{phase}"
                subprocess.run([ROOT / "scripts/build-uefi.sh"], check=True,
                               stdout=subprocess.DEVNULL,
                               env=dict(os.environ, AETHER_BUILD_DIR=str(build),
                                        AETHER_TEST_JOURNAL_FAIL=str(phase)))
                wrapper = work / f"fault-{phase}.c"
                wrapper.write_text(f'#define AETHER_DELETE_FAULT_PHASE {phase}\n#include "{source}"\n')
                source = wrapper
            init = work / f"init-{phase}.aex"
            build_program(source, init)
            for firmware in ("bios", "uefi"):
                disk = work / f"{firmware}-{phase}.raw"
                afs.format_image(disk, 1024 * 1024)
                for name, path in (("init.aex", init), ("deny.aex", work / "deny.aex"),
                                   ("source.txt", payload), ("occupied.txt", payload), ("empty", empty)):
                    afs.put_file(disk, name, path)
                for marker in (b"AETHER DELETE PASS", b"AETHER DELETE PERSISTED"):
                    boot(work, disk, firmware, marker, build, b"AETHER DELETE FAILED")
                    afs.inspect_image(disk)
                    assert read_file(disk, "replacement.txt") == b"payload"
                    for name in ("source.txt", "empty"):
                        try:
                            read_file(disk, name)
                        except AssertionError:
                            continue
                        raise AssertionError(f"{name} still exists")
                print(f"{firmware}: delete, remount and journal phase {phase} passed", flush=True)


if __name__ == "__main__":
    main()
