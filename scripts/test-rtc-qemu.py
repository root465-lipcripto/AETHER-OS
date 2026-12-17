#!/usr/bin/env python3
"""Verify the CMOS boot time and advancing UTC syscall in BIOS and UEFI guests."""
from datetime import datetime, timedelta, timezone
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "scripts")]
import afs
from qemu_user_session import run


def main():
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="rtc-") as directory:
        work = Path(directory)
        now = datetime.now(timezone.utc)
        bounds = [int((now+timedelta(seconds=s)).strftime("%Y%m%d%H%M%S")) for s in (-120, 120)]
        (work / "clock_fixture.h").write_text(
            f"#define FIXTURE_EARLIEST UINT64_C({bounds[0]})\n"
            f"#define FIXTURE_LATEST UINT64_C({bounds[1]})\n")
        shutil.copyfile(ROOT / "tests/aex-clock.c", work / "clock.c")
        subprocess.run([ROOT / "scripts/build-aex-c.sh", work / "clock.c", work / "init.aex",
                        "init"], check=True)
        afs.format_image(work / "afs.raw", 1024 * 1024)
        afs.put_file(work / "afs.raw", "init.aex", work / "init.aex")
        for firmware in ("BIOS", "UEFI"):
            for cpus in (1, 4):
                run(work, firmware, cpus, (b"AETHER RTC UTC=", b"AETHER USER UTC CLOCK OK"),
                    "UTC clock and syscall", require_parallel=False)


if __name__ == "__main__":
    main()
