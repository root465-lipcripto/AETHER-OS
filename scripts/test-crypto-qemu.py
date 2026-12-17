#!/usr/bin/env python3
"""Run published cryptographic vectors inside isolated AEX programs."""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
from qemu_user_session import run


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="crypto-") as directory:
        work = Path(directory)
        image = work / "init.aex"
        subprocess.run([ROOT / "scripts/build-aex-c.sh", ROOT / "tests/aex-crypto.c",
                        image, "init", ROOT / "userspace/sha256.c", ROOT / "userspace/tls13_keys.c",
                        ROOT / "userspace/chacha20_poly1305.c", ROOT / "userspace/tls13_record.c",
                        ROOT / "userspace/x25519.c"],
                       check=True)
        afs.format_image(work / "afs.raw", 1024 * 1024)
        afs.put_file(work / "afs.raw", "init.aex", image)
        for firmware in ("BIOS", "UEFI"):
            for count in (1, 4):
                run(work, firmware, count, (b"AETHER CRYPTO VECTORS OK",), "crypto vectors",
                    require_parallel=False)


if __name__ == "__main__":
    main()
