#!/usr/bin/env python3
"""Build an AETHER GPT system disk image from an ESP and an AFS image."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

import afs
import gpt


def build(esp: Path, volume: Path, output: Path, replace=False):
    if not esp.is_file() or not volume.is_file():
        raise ValueError("ESP and AFS inputs must be regular files")
    if output.resolve() in (esp.resolve(), volume.resolve()):
        raise ValueError("output must differ from both inputs")
    if esp.stat().st_size % 512:
        raise ValueError("ESP size must be a multiple of 512 bytes")
    for name in ("::/EFI/BOOT/BOOTX64.EFI", "::/AETHER/KERNEL.BIN"):
        subprocess.run(["mdir", "-i", str(esp), name], check=True, stdout=subprocess.DEVNULL)
    afs.inspect_image(volume)
    if output.is_symlink() or (output.exists() and (not replace or not output.is_file())):
        raise ValueError("output must be a new file or an explicitly replaceable regular file")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent, prefix=".system-disk-") as tmp:
        image = Path(tmp) / "disk.raw"
        gpt.create_partitioned_image(image, 512, [
            (gpt.ESP_TYPE, "AETHER EFI", esp),
            (gpt.AFS_TYPE, "AETHER AFS", volume),
        ])
        if replace:
            os.replace(image, output)
        else:
            os.link(image, output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("esp", type=Path)
    parser.add_argument("afs", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--replace", action="store_true", help="replace an existing regular output file")
    args = parser.parse_args()
    build(args.esp, args.afs, args.output, args.replace)
    print(f"AETHER system disk: {args.output}")


if __name__ == "__main__":
    main()
