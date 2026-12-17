#!/usr/bin/env python3
"""Build an AETHER trust bundle from an explicitly supplied PEM certificate file."""
import argparse
import base64
import ctypes
import hashlib
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CERT = re.compile(rb"-----BEGIN CERTIFICATE-----\s*([A-Za-z0-9+/=\s]+?)\s*-----END CERTIFICATE-----")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path, help="PEM file of explicitly trusted roots")
    parser.add_argument("output", type=Path, help="ATB1 output file")
    parser.add_argument("--skip-unsupported", action="store_true",
                        help="omit roots outside the current native verification profile")
    parser.add_argument("--replace", action="store_true", help="replace an existing regular output")
    args = parser.parse_args()
    if args.output.is_symlink() or (args.output.exists() and
            (not args.replace or not args.output.is_file())):
        parser.error("output exists or is a symlink")
    source = args.input.read_bytes()
    matches = list(CERT.finditer(source))
    remainder = CERT.sub(b"", source)
    if not matches or any(line.strip() and not line.lstrip().startswith(b"#")
                          for line in remainder.splitlines()):
        parser.error("expected only PEM certificates, whitespace and comment lines")
    accepted, seen = [], set()
    with tempfile.TemporaryDirectory() as directory:
        library = Path(directory) / "verify.so"
        subprocess.run(["cc", "-std=c11", "-O2", "-fPIC", "-shared", "-I", ROOT / "userspace",
                        ROOT / "userspace/sha256.c", ROOT / "userspace/rsa_verify.c",
                        ROOT / "userspace/x509_verify.c", "-o", library], check=True)
        lib = ctypes.CDLL(str(library))
        verify = lib.aether_x509_anchor_supported
        verify.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
        verify.restype = ctypes.c_bool
        for match in matches:
            raw = base64.b64decode(re.sub(rb"\s", b"", match.group(1)), validate=True)
            fingerprint = hashlib.sha256(raw).hexdigest()
            if fingerprint in seen:
                continue
            seen.add(fingerprint)
            if not verify(raw, len(raw)):
                if not args.skip_unsupported:
                    parser.error(f"unsupported or invalid root SHA256={fingerprint}")
                print(f"Skipped SHA256={fingerprint}", file=sys.stderr)
                continue
            accepted.append(raw)
            print(f"Accepted SHA256={fingerprint}")
    if not 1 <= len(accepted) <= 128:
        parser.error("bundle must contain 1 to 128 supported roots")
    result = b"ATB1" + len(accepted).to_bytes(2, "big") + b"\0\0"
    result += b"".join(len(cert).to_bytes(3, "big") + cert for cert in accepted)
    if len(result) > 512 * 1024:
        parser.error("bundle exceeds the native size limit")
    with args.output.open("wb" if args.replace else "xb") as output:
        output.write(result)
    print(f"Wrote {len(accepted)} roots, {len(result)} bytes to {args.output}")


if __name__ == "__main__":
    main()
