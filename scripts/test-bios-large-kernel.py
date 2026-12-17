#!/usr/bin/env python3
"""Verify BIOS boot and hashing beyond the old 96 KiB kernel slot."""

import os
import subprocess
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build/bios-large-kernel"
QEMU = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")


def observe(image: Path, marker: bytes, name: str, debug: bool = False) -> None:
    serial_path = BUILD / f"{name}-serial.log"
    debug_path = BUILD / f"{name}-debug.log"
    debug_path.write_bytes(b"")
    command = [QEMU, "-machine", "pc", "-cpu", os.environ.get("AETHER_QEMU_CPU", "qemu64"),
               "-m", "256M", "-drive", f"format=raw,file={image},if=ide",
               "-display", "none", "-serial", "stdio", "-monitor", "none",
               "-debugcon", f"file:{debug_path}", "-global", "isa-debugcon.iobase=0xe9",
               "-no-reboot", "-no-shutdown"]
    with serial_path.open("wb") as serial:
        process = subprocess.Popen(command, stdout=serial, stderr=subprocess.STDOUT)
        try:
            deadline = time.monotonic() + 12
            while time.monotonic() < deadline and process.poll() is None:
                if marker in (debug_path if debug else serial_path).read_bytes():
                    if debug and b"AETHER OS BOOT OK" in serial_path.read_bytes():
                        raise RuntimeError("damaged image reached the kernel")
                    return
                time.sleep(0.1)
            raise RuntimeError(f"missing {marker!r} in {name} boot logs")
        finally:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def main() -> None:
    BUILD.mkdir(parents=True, exist_ok=True)
    env = {**os.environ, "AETHER_BUILD_DIR": str(BUILD), "AETHER_TEST_BIOS_PADDING": "0"}
    subprocess.run([str(ROOT / "scripts/build.sh")], cwd=ROOT, env=env, check=True,
                   stdout=subprocess.DEVNULL)
    _, base_size, _ = map(int, (BUILD / "kernel-layout.txt").read_text().split())
    # Leave room for alignment changes while exercising the last BIOS chunks.
    padding = max(4096, ((252 * 1024 - 8192 - base_size) // 4096) * 4096)
    env.update(AETHER_TEST_BIOS_PADDING="1", AETHER_TEST_BIOS_PADDING_BYTES=str(padding))
    subprocess.run([str(ROOT / "scripts/build.sh")], cwd=ROOT, env=env, check=True)
    header_offset, kernel_size, _ = map(int, (BUILD / "kernel-layout.txt").read_text().split())
    payload_offset = int((BUILD / "kernel-payload-offset.txt").read_text())
    if header_offset <= 65535 or kernel_size <= 235 * 1024:
        raise RuntimeError("test kernel did not approach the expanded BIOS slot limit")
    image = BUILD / "AETHER.img"
    observe(image, b"AETHER OS BOOT OK", "valid")
    corrupted = bytearray(image.read_bytes())
    # Alter a byte beyond the old slot, leaving the header intact.
    damage_offset = 131072 + 32
    if header_offset <= damage_offset < header_offset + 56:
        damage_offset = header_offset + 56
    corrupted[512 + payload_offset + damage_offset] ^= 1
    damaged = BUILD / "AETHER-corrupt.img"
    damaged.write_bytes(corrupted)
    observe(damaged, b"AetherBoot: kernel image invalid or damaged", "corrupt", debug=True)
    corrupted = bytearray(image.read_bytes())
    corrupted[512 + payload_offset + kernel_size - 1] ^= 1
    damaged.write_bytes(corrupted)
    observe(damaged, b"AetherBoot: kernel image invalid or damaged", "corrupt-end", debug=True)
    print(f"BIOS boot and corruption rejection passed with {kernel_size} kernel bytes")


if __name__ == "__main__":
    main()
