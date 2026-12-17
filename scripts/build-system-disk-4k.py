#!/usr/bin/env python3
"""Build the AETHER 4 KiB logical-sector UEFI system disk."""
from pathlib import Path
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import system_disk


def main():
    build = ROOT / "build"
    with tempfile.TemporaryDirectory(dir=build, prefix=".esp4k-") as temp:
        esp = Path(temp) / "esp.img"
        system_disk.make_esp(build / "BOOTX64.EFI", build / "kernel.bin", esp, 4096)
        system_disk.build(esp, build / "AETHER-desktop.afs", build / "AETHER-system-4k.raw",
                          replace=True, logical=4096)
    print(f"AETHER 4 KiB system disk: {build / 'AETHER-system-4k.raw'}")


if __name__ == "__main__":
    main()
