#!/usr/bin/env python3
"""Measure large overlapping window moves with two damage merge policies."""
import argparse
import os
from pathlib import Path
import re
import runpy
import selectors
import statistics
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
guest_command = runpy.run_path(str(ROOT / "scripts/test-virtio-recovery.py"))["guest_command"]
PROFILE = re.compile(rb"AETHER REPAINT PROFILE (\d+) (\d+) (\d+)")


def program(source, output):
    subprocess.run([ROOT / "scripts/build-aex-c.sh", source, output, output.stem],
                   check=True, stdout=subprocess.DEVNULL)


def make_init(work):
    obj, code, data = (work / name for name in ("init.o", "init.code", "init.data"))
    subprocess.run(["as", "--64", "-o", obj, ROOT / "examples/init.S"], check=True)
    for section, output in ((".text", code), (".data", data)):
        subprocess.run(["objcopy", "-O", "binary", f"--only-section={section}", obj, output], check=True)
    subprocess.run([sys.executable, ROOT / "tools/aex.py", "pack", work / "init.aex",
                    "--code", code, "--data", data, "--bss-size", "0", "--stack-pages", "2"],
                   check=True, stdout=subprocess.DEVNULL)


def run(work, disk):
    command = guest_command("uefi", "bench", ROOT / "build", work)
    command += ["-drive", f"if=none,id=afs,format=raw,file={disk}",
                "-device", "virtio-blk-pci,drive=afs,disable-legacy=on"]
    with subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT) as process:
        output = bytearray()
        try:
            with selectors.DefaultSelector() as selector:
                selector.register(process.stdout, selectors.EVENT_READ)

                def until(marker, timeout):
                    deadline = time.monotonic() + timeout
                    while marker not in output and b"AETHER BENCH FAILED" not in output and time.monotonic() < deadline:
                        for key, _ in selector.select(1):
                            part = os.read(key.fd, 65536)
                            if not part:
                                raise RuntimeError(output[-4000:])
                            output.extend(part)
                    if marker not in output or b"AETHER BENCH FAILED" in output:
                        raise AssertionError(output[-4000:])

                until(b"aether> ", 60)
                process.stdin.write(b"start backdrop\n")
                process.stdin.flush()
                until(b"AETHER BENCH BACKDROP READY", 90)
                process.stdin.write(b"start bench\n")
                process.stdin.flush()
                until(b"AETHER BENCH DONE", 180)
                return bytes(output)
        finally:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runs", type=int, default=3)
    args = parser.parse_args()
    if not 1 <= args.runs <= 10:
        parser.error("--runs must be between 1 and 10")
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="compositor-bench-") as tmp:
        root = Path(tmp)
        make_init(root)
        program(ROOT / "tests/compositor_bench_client.c", root / "bench.aex")
        program(ROOT / "tests/compositor_bench_background.c", root / "backdrop.aex")
        config = root / "services.cfg"
        config.write_bytes(b"compositor\n")
        policies = (0, 5, 15)
        results = {percent: {} for percent in policies}
        for percent in policies:
            work = root / str(percent)
            work.mkdir()
            wrapper = work / "compositor.c"
            wrapper.write_text(f"#define AETHER_COMPOSITOR_PROFILE 1\n"
                               f"#define AETHER_DAMAGE_MERGE_EXTRA_PERCENT {percent}u\n"
                               f'#include "{ROOT / "userspace/compositor_service.c"}"\n')
            program(wrapper, work / "compositor.aex")
            disk = work / "disk.afs"
            afs.format_image(disk, 4 * 1024 * 1024)
            for name, source in (("init.aex", root / "init.aex"), ("services.cfg", config),
                                 ("compositor", work / "compositor.aex"), ("bench", root / "bench.aex"),
                                 ("backdrop", root / "backdrop.aex")):
                afs.put_file(disk, name, source)
        for iteration in range(args.runs):
            order = policies if iteration % 2 == 0 else tuple(reversed(policies))
            for percent in order:
                work = root / str(percent)
                output = run(work, work / "disk.afs")
                for scenario in ("HORIZONTAL", "DIAGONAL", "JUMP"):
                    begin = f"AETHER BENCH BEGIN {scenario}".encode()
                    end = f"AETHER BENCH END {scenario}".encode()
                    section = output.split(begin, 1)[1].split(end, 1)[0]
                    samples = [tuple(map(int, match)) for match in PROFILE.findall(section)]
                    if len(samples) != 12:
                        raise AssertionError(f"{scenario}: expected 12 repaints, got {len(samples)}")
                    entry = results[percent].setdefault(scenario, [])
                    entry.extend(samples)
                print(f"Completed run {iteration + 1}/{args.runs} at {percent}%", flush=True)
        print("merge_extra scenario pixels_per_run median_tsc_ticks regions_per_run")
        for percent, scenarios in results.items():
            for scenario, samples in scenarios.items():
                pixels = sum(s[0] for s in samples) // args.runs
                ticks = int(statistics.median(s[1] for s in samples))
                regions = sum(s[2] for s in samples) / args.runs
                print(f"{percent}% {scenario} {pixels} {ticks} {regions:g}")
        print("QEMU TSC ticks include scheduling and surface syscalls. Repeat before tuning for hardware.")


if __name__ == "__main__":
    main()
