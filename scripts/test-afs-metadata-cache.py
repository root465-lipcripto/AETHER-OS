#!/usr/bin/env python3
"""Check AFS metadata caching with a counted, file-backed block device."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs

with tempfile.TemporaryDirectory(prefix="aether-afs-cache-") as directory:
    work = Path(directory)
    disk, empty, executable = (work / name for name in ("disk.raw", "empty", "test"))
    afs.format_image(disk, 1024 * 1024)
    empty.write_bytes(b"")
    for index in range(40):
        afs.put_file(disk, f"file{index:02}", empty)
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-Wall", "-Wextra", "-Werror",
                    "-ffunction-sections", "-fdata-sections", "-Wl,--gc-sections",
                    "-I", str(ROOT / "kernel"), str(ROOT / "kernel/afs.c"),
                    str(ROOT / "tests/test_afs_metadata_cache.c"), "-o", str(executable)],
                   check=True)
    subprocess.run([executable, disk], check=True)
    afs.inspect_image(disk)
