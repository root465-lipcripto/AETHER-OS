#!/usr/bin/env python3
"""Exercise shared user address spaces and guarded thread stacks in QEMU."""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs  # noqa: E402
from qemu_user_session import run


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="threads-") as directory:
        work = Path(directory)
        image = work / "init.aex"
        subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests/aex-threads.c",
                        image, "init"], check=True)
        afs.format_image(work / "afs.raw", 1024 * 1024)
        afs.put_file(work / "afs.raw", "init.aex", image)
        markers = (b"AETHER THREAD JOIN OK", b"AETHER THREAD SURVIVED ROOT")
        for firmware in ("BIOS", "UEFI"):
            for count in (1, 2, 4, 8):
                run(work, firmware, count, markers, "shared threads and lifetime")


if __name__ == "__main__":
    main()
