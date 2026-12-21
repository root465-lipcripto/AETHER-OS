#!/usr/bin/env python3
"""Create and verify signed AETHER update packages. Requires python-cryptography."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import struct

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa

HEADER = struct.Struct("<8sIIQQII24s32s")
MAGIC = b"AETHUPD1"
SIGNATURE_SIZE = 256
MAX_PAYLOAD = 16 * 1024 * 1024
KINDS = {"kernel": 1, "aex": 2}
PSS = padding.PSS(mgf=padding.MGF1(hashes.SHA256()), salt_length=32)


def public_key(path):
    key = serialization.load_pem_public_key(path.read_bytes())
    if not isinstance(key, rsa.RSAPublicKey) or key.key_size != 2048 or key.public_numbers().e != 65537:
        raise ValueError("a 2048-bit RSA public key with exponent 65537 is required")
    return key


def parse_header(header):
    if len(header) != HEADER.size:
        raise ValueError("invalid header size")
    magic, version, arch, sequence, size, kind, reserved, raw_target, digest = HEADER.unpack(header)
    target = raw_target.rstrip(b"\0")
    if (magic != MAGIC or version != 1 or arch != 1 or not sequence or
            not 0 < size <= MAX_PAYLOAD or kind not in KINDS.values() or reserved or
            not 0 < len(target) < 24 or not re.fullmatch(rb"[a-z0-9_-]+", target) or
            b"\0" in target or (kind == 1 and target != b"kernel")):
        raise ValueError("invalid manifest")
    return sequence, size, kind, target.decode("ascii"), digest


def pack(key, sequence, kind, target, payload):
    if not isinstance(key, rsa.RSAPrivateKey) or key.key_size != 2048 or key.public_key().public_numbers().e != 65537:
        raise ValueError("a 2048-bit RSA private key with exponent 65537 is required")
    if not 0 < sequence < 1 << 64 or not 0 < len(payload) <= MAX_PAYLOAD:
        raise ValueError("invalid sequence or payload size")
    if kind not in KINDS or not re.fullmatch(r"[a-z0-9_-]{1,23}", target):
        raise ValueError("invalid kind or target")
    header = HEADER.pack(MAGIC, 1, 1, sequence, len(payload), KINDS[kind], 0,
                         target.encode("ascii"), hashlib.sha256(payload).digest())
    parse_header(header)
    return header + key.sign(header, PSS, hashes.SHA256()) + payload


def verify(key, package, installed_sequence):
    if not 0 <= installed_sequence < 1 << 64:
        raise ValueError("invalid installed sequence")
    header = package[:HEADER.size]
    sequence, size, kind, target, digest = parse_header(header)
    if len(package) != HEADER.size + SIGNATURE_SIZE + size:
        raise ValueError("invalid package length")
    try:
        key.verify(package[HEADER.size:HEADER.size + SIGNATURE_SIZE], header, PSS, hashes.SHA256())
    except InvalidSignature as exc:
        raise ValueError("invalid signature") from exc
    if sequence <= installed_sequence:
        raise ValueError("rollback rejected")
    if hashlib.sha256(package[HEADER.size + SIGNATURE_SIZE:]).digest() != digest:
        raise ValueError("payload digest mismatch")
    return sequence, kind, target, size


def read_package(path):
    with path.open("rb") as source:
        data = source.read(HEADER.size + SIGNATURE_SIZE + MAX_PAYLOAD + 1)
    if len(data) > HEADER.size + SIGNATURE_SIZE + MAX_PAYLOAD:
        raise ValueError("package too large")
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    create = commands.add_parser("pack")
    create.add_argument("--private-key", type=Path, required=True)
    create.add_argument("--sequence", type=int, required=True)
    create.add_argument("--kind", choices=KINDS, required=True)
    create.add_argument("--target", required=True)
    create.add_argument("--payload", type=Path, required=True)
    create.add_argument("--output", type=Path, required=True, help="new file, never overwritten")
    check = commands.add_parser("verify")
    check.add_argument("--public-key", type=Path, required=True)
    check.add_argument("--installed-sequence", type=int, required=True)
    check.add_argument("package", type=Path)
    args = parser.parse_args()
    try:
        if args.command == "pack":
            key = serialization.load_pem_private_key(args.private_key.read_bytes(), password=None)
            with args.payload.open("rb") as source:
                payload = source.read(MAX_PAYLOAD + 1)
            package = pack(key, args.sequence, args.kind, args.target, payload)
            with args.output.open("xb") as destination:
                destination.write(package)
                destination.flush()
                os.fsync(destination.fileno())
            print(f"Created {args.output}")
        else:
            sequence, kind, target, size = verify(public_key(args.public_key),
                read_package(args.package), args.installed_sequence)
            print(f"Verified sequence={sequence} kind={kind} target={target} bytes={size}")
    except (ValueError, OSError, TypeError) as exc:
        parser.exit(1, f"update package: {exc}\n")


if __name__ == "__main__":
    main()
