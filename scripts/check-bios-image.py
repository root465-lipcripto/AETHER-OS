#!/usr/bin/env python3
"""Check the built BIOS image against its independently generated components."""
from pathlib import Path

build = Path("build")
image = (build / "AETHER.img").read_bytes()
payload = (build / "stage2.bin").read_bytes()
kernel = (build / "kernel.bin").read_bytes()
offset = int((build / "kernel-payload-offset.txt").read_text())

assert image[510:512] == b"\x55\xaa", "missing boot signature"
assert 64 * 512 <= len(payload) <= 512 * 512, "payload outside low-memory bounds"
assert len(payload) % (64 * 512) == 0, "partial BIOS transfer"
assert len(image) == 512 + len(payload), "incorrect disk image length"
assert image[512:] == payload, "payload differs from built stage 2"
assert offset == 4096 and offset + len(kernel) <= len(payload), "kernel outside slot"
assert payload[offset:offset + len(kernel)] == kernel, "embedded kernel differs"
print("BIOS image structure and embedded kernel verified")
