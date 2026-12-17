#!/usr/bin/env python3
"""Check compiler-generated local-exec TLS across AEX threads."""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs  # noqa: E402
from qemu_user_session import run


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="tls-") as directory:
        work = Path(directory)
        image = work / "init.aex"
        subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests/aex-tls.c",
                        image, "init"], check=True)
        afs.format_image(work / "afs.raw", 1024 * 1024)
        afs.put_file(work / "afs.raw", "init.aex", image)
        for firmware in ("BIOS", "UEFI"):
            for count in (1, 2, 4, 8):
                run(work, firmware, count, (b"AETHER TLS OK",), "compiler TLS")
        for variant, source, marker in (
            ("bss", "aex-tls-bss.c", b"AETHER TLS BSS OK"),
            ("data", "aex-tls-data.c", b"AETHER TLS DATA OK"),
        ):
            case = work / variant
            case.mkdir()
            image = case / "init.aex"
            subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests" / source,
                            image, "init"], check=True)
            afs.format_image(case / "afs.raw", 1024 * 1024)
            afs.put_file(case / "afs.raw", "init.aex", image)
            for firmware in ("BIOS", "UEFI"):
                run(case, firmware, 1, (marker,), f"TLS {variant} layout")


if __name__ == "__main__":
    main()
