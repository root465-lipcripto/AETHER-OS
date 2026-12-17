#!/usr/bin/env python3
"""Verify private futex wait/wake and unmap behavior in QEMU."""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs  # noqa: E402
from qemu_user_session import run


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="futex-") as directory:
        work = Path(directory)
        afs.format_image(work / "afs.raw", 1024 * 1024)
        for name, source in (("init.aex", "aex-futex.c"), ("futex-child", "aex-futex-child.c")):
            image = work / (name + ".aex")
            subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests" / source,
                            image, name], check=True)
            afs.put_file(work / "afs.raw", name, image)
        for firmware in ("BIOS", "UEFI"):
            for count in (1, 2, 4, 8):
                run(work, firmware, count, (b"AETHER FUTEX OK",), "private futexes")


if __name__ == "__main__":
    main()
