#!/usr/bin/env python3
"""Boot the development launcher and verify guest state survives a rebuild."""
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import time

ROOT = Path(__file__).resolve().parents[1]
LAUNCH = ROOT / "scripts/aether-launch"
sys.path.insert(0, str(ROOT / "tools"))
import launcher_state


def wait_for(process, marker, output, timeout=90):
    deadline = time.monotonic() + timeout
    while marker not in output:
        if time.monotonic() >= deadline or process.poll() is not None:
            raise RuntimeError(f"Missing {marker!r}: {output[-3000:]!r}")
        if select.select([process.stdout], [], [], 0.2)[0]:
            chunk = os.read(process.stdout.fileno(), 65536)
            if not chunk:
                raise RuntimeError(f"Launcher closed: {output[-3000:]!r}")
            output.extend(chunk)


def boot(state, rebuild, action):
    args = [str(LAUNCH), "--state-dir", str(state), "--headless", "--serial", "--offline"]
    if not rebuild:
        args.append("--no-build")
    process = subprocess.Popen(args, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                               stderr=subprocess.STDOUT)
    output = bytearray()
    try:
        wait_for(process, b"AETHER USER COMPOSITOR SERVICE READY", output)
        action(process, output, args)
    finally:
        process.terminate()
        try:
            process.wait(timeout=15)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
        process.stdin.close()
        process.stdout.close()


def main():
    (ROOT / "build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="launcher-test-") as tmp:
        state = Path(tmp)

        def create(process, output, args):
            other = subprocess.run(args + ["--no-build"], capture_output=True, timeout=10)
            if other.returncode == 0 or b"ya hay un launcher" not in other.stderr:
                raise RuntimeError("Concurrent launch was not rejected")
            process.stdin.write(b"mkdir launcher-notes\n")
            process.stdin.flush()
            wait_for(process, b"directory created", output)

        boot(state, True, create)
        generation = launcher_state.current_generation(state)
        if generation is None or "launcher-notes" not in launcher_state.read_tree(generation / "desktop.afs"):
            raise RuntimeError("Guest directory was not persisted")

        def verify(process, output, _args):
            process.stdin.write(b"ls\n")
            process.stdin.flush()
            wait_for(process, b"launcher-notes", output)

        boot(state, True, verify)
        print("Launcher QEMU boot, exclusive lock, guest writes and rebuild persistence: PASS")


if __name__ == "__main__":
    main()
