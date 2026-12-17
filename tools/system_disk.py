#!/usr/bin/env python3
"""Build an AETHER GPT system disk image from an ESP and an AFS image."""
import argparse
import os
from pathlib import Path
import subprocess
import tempfile

import afs
import gpt


def make_esp(boot: Path, kernel: Path, output: Path, logical=4096):
    """Create a FAT32 ESP with a sector size matching the target disk."""
    if logical not in (512, 4096) or not boot.is_file() or not kernel.is_file():
        raise ValueError("invalid logical size or boot files")
    size = (300 if logical == 4096 else 64) * 1024 * 1024
    with output.open("xb") as image:
        image.truncate(size)
    subprocess.run(["mkfs.fat", "-F", "32", "-S", str(logical), "-s", "1",
                    "-n", "AETHER", output], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["mmd", "-i", output, "::/EFI", "::/EFI/BOOT", "::/AETHER"], check=True)
    for source, destination in ((boot, "::/EFI/BOOT/BOOTX64.EFI"), (kernel, "::/AETHER/KERNEL.BIN")):
        subprocess.run(["mcopy", "-i", output, source, destination], check=True)
    subprocess.run(["fsck.fat", "-n", output], check=True, stdout=subprocess.DEVNULL)


def build(esp: Path, volume: Path, output: Path, replace=False, logical=512,
          bios_mbr=None, bios_stage=None, bios_payload=None):
    if not esp.is_file() or not volume.is_file():
        raise ValueError("ESP and AFS inputs must be regular files")
    if output.resolve() in (esp.resolve(), volume.resolve()):
        raise ValueError("output must differ from both inputs")
    bios_inputs = (bios_mbr, bios_stage, bios_payload)
    if any(bios_inputs) and (not all(bios_inputs) or logical != 512 or
                             any(not path.is_file() for path in bios_inputs)):
        raise ValueError("BIOS boot requires three regular files and 512-byte sectors")
    if any(path and path.resolve() == output.resolve() for path in bios_inputs):
        raise ValueError("output must differ from BIOS inputs")
    if logical not in (512, 4096) or esp.stat().st_size % logical:
        raise ValueError("ESP size must match the logical sector size")
    with esp.open("rb") as image:
        bpb = image.read(512)
    if (len(bpb) != 512 or int.from_bytes(bpb[11:13], "little") != logical or
            bpb[510:512] != b"\x55\xaa" or int.from_bytes(bpb[17:19], "little") != 0 or
            int.from_bytes(bpb[36:40], "little") == 0):
        raise ValueError("ESP must be FAT32 with the requested logical sector size")
    for name in ("::/EFI/BOOT/BOOTX64.EFI", "::/AETHER/KERNEL.BIN"):
        subprocess.run(["mdir", "-i", str(esp), name], check=True, stdout=subprocess.DEVNULL)
    afs.inspect_image(volume)
    if output.is_symlink() or (output.exists() and (not replace or not output.is_file())):
        raise ValueError("output must be a new file or an explicitly replaceable regular file")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent, prefix=".system-disk-") as tmp:
        image = Path(tmp) / "disk.raw"
        contents = [
            (gpt.ESP_TYPE, "AETHER EFI", esp),
            (gpt.AFS_TYPE, "AETHER AFS", volume),
        ]
        mbr = None
        if bios_mbr:
            stage = bios_stage.read_bytes()
            payload = bios_payload.read_bytes()
            if not stage or len(stage) > 4096 or len(payload) != 512 * 512:
                raise ValueError("invalid BIOS stage or payload size")
            boot_partition = Path(tmp) / "bios.bin"
            boot_partition.write_bytes(stage.ljust(4096, b"\0") + payload)
            contents.insert(0, (gpt.BIOS_TYPE, "AETHER BIOS", boot_partition))
            mbr = bios_mbr.read_bytes()
        gpt.create_partitioned_image(image, logical, contents, mbr)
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
    parser.add_argument("--logical-size", type=int, choices=(512, 4096), default=512)
    parser.add_argument("--bios-mbr", type=Path)
    parser.add_argument("--bios-stage", type=Path)
    parser.add_argument("--bios-payload", type=Path)
    args = parser.parse_args()
    build(args.esp, args.afs, args.output, args.replace, args.logical_size,
          args.bios_mbr, args.bios_stage, args.bios_payload)
    print(f"AETHER system disk: {args.output}")


if __name__ == "__main__":
    main()
