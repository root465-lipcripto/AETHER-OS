#!/usr/bin/env python3
"""Generate a public-key initializer for the provisioned UEFI loader."""
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from update_package import public_key

if len(sys.argv) != 3:
    raise SystemExit("usage: boot-key-header.py PUBLIC.pem OUTPUT.h")
try:
    modulus = public_key(Path(sys.argv[1])).public_numbers().n.to_bytes(256, "big")
    Path(sys.argv[2]).write_text("#define AETHER_BOOT_KEY_BYTES {" +
        ",".join(f"0x{x:02x}" for x in modulus) + "}\n", encoding="ascii")
except (OSError, ValueError) as error:
    raise SystemExit(f"boot key: {error}") from error
