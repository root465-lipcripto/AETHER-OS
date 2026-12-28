#!/usr/bin/env python3
"""Provision and manage signed UEFI boot slots in an AETHER directory."""
import argparse
from dataclasses import dataclass, replace
import hashlib
import os
from pathlib import Path
import struct
import tempfile

from update_package import MAX_PAYLOAD, HEADER, SIGNATURE_SIZE, public_key, verify
from afs import read_file as afs_read_file

RECORD = struct.Struct("<8sQQQBBB5x")
MAGIC = b"AETHBST1"
NONE = 255
ATTEMPTS = 3
MAX_GENERATION = (1 << 64) - 1
SLOTS = ("SLOTA.PKG", "SLOTB.PKG")
RECORDS = ("BOOT0.CTL", "BOOT1.CTL")
KERNEL_HEADER = struct.Struct("<QIIIIQQQII")
KERNEL_MAGIC = 0x4e52454b48544541


@dataclass(frozen=True)
class State:
    generation: int
    confirmed_sequence: int
    trial_sequence: int
    confirmed_slot: int
    trial_slot: int
    attempts: int

    def valid(self):
        return (0 < self.generation <= MAX_GENERATION and
                0 < self.confirmed_sequence <= MAX_GENERATION and
                self.confirmed_slot in (0, 1) and
                ((self.trial_slot == NONE and self.trial_sequence == self.attempts == 0) or
                 (self.trial_slot in (0, 1) and self.trial_slot != self.confirmed_slot and
                  self.confirmed_sequence < self.trial_sequence <= MAX_GENERATION and
                  0 <= self.attempts <= ATTEMPTS)))

    def encode(self):
        if not self.valid():
            raise ValueError("invalid boot state")
        body = RECORD.pack(MAGIC, self.generation, self.confirmed_sequence,
                           self.trial_sequence, self.confirmed_slot, self.trial_slot, self.attempts)
        return body + hashlib.sha256(body).digest()

    @classmethod
    def decode(cls, data):
        if len(data) != 72 or hashlib.sha256(data[:40]).digest() != data[40:]:
            raise ValueError("invalid boot record checksum or size")
        magic, *fields = RECORD.unpack(data[:40])
        state = cls(*fields)
        if magic != MAGIC or any(data[35:40]) or not state.valid():
            raise ValueError("invalid boot record")
        return state

    def next(self, **changes):
        if self.generation == MAX_GENERATION:
            raise ValueError("boot generation exhausted")
        return replace(self, generation=self.generation + 1, **changes)


def select(records):
    valid = []
    for index, data in enumerate(records):
        try:
            valid.append((index, State.decode(data)))
        except ValueError:
            pass
    if not valid:
        raise ValueError("no valid boot record")
    if len(valid) == 2 and valid[0][1].generation == valid[1][1].generation:
        if valid[0][1] != valid[1][1]:
            raise ValueError("conflicting boot records")
    return max(valid, key=lambda item: item[1].generation)


def read_state(directory):
    records = []
    for name in RECORDS:
        try:
            records.append((directory / name).read_bytes())
        except FileNotFoundError:
            records.append(b"")
    return select(records)


def checked_package(key, path, floor):
    with path.open("rb") as f:
        data = f.read(MAX_PAYLOAD + HEADER.size + SIGNATURE_SIZE + 1)
    return checked_package_data(key, data, floor)


def read_package(path):
    with path.open("rb") as f:
        data = f.read(MAX_PAYLOAD + HEADER.size + SIGNATURE_SIZE + 1)
    if len(data) > MAX_PAYLOAD + HEADER.size + SIGNATURE_SIZE:
        raise ValueError("package too large")
    return data


def checked_package_data(key, data, floor):
    sequence, kind, target, _ = verify(key, data, floor)
    if kind != 1 or target != "kernel":
        raise ValueError("a signed kernel package is required")
    validate_kernel(data[HEADER.size + SIGNATURE_SIZE:])
    return sequence, data


def candidate_from_afs(image_path):
    """Read a complete raw or chunked candidate from a validated AFS image."""
    maximum = 65536 * 6
    descriptor = afs_read_file(image_path, "candidate.pkg", maximum)
    if descriptor.startswith(b"AETHBAD1"):
        raise ValueError("AFS candidate is marked incomplete")
    if descriptor.startswith(b"AETHUPD1"):
        if len(descriptor) > 65536:
            raise ValueError("raw AFS candidate exceeds the single-file limit")
        return descriptor
    if descriptor.startswith(b"AETHSTG1"):
        if len(descriptor) != 48:
            raise ValueError("invalid AFS candidate descriptor size")
        length = struct.unpack_from("<Q", descriptor, 8)[0]
        digest = descriptor[16:48]
        if not 65536 < length <= maximum:
            raise ValueError("invalid AFS candidate length")
        chunks = []
        remaining = length
        index = 0
        while remaining:
            expected = min(65536, remaining)
            part = afs_read_file(image_path, f"candidate.{index}", 65536)
            if len(part) != expected:
                raise ValueError("AFS candidate chunk length mismatch")
            chunks.append(part)
            remaining -= len(part)
            index += 1
        data = b"".join(chunks)
        if hashlib.sha256(data).digest() != digest:
            raise ValueError("AFS candidate digest mismatch")
        return data
    if len(descriptor) > 65536:
        raise ValueError("raw AFS candidate exceeds the single-file limit")
    return descriptor


def stage_data(directory, key, data):
    current, state = read_state(directory)
    if state.trial_slot != NONE:
        raise ValueError("a trial is already pending")
    sequence, data = checked_package_data(key, data, state.confirmed_sequence)
    slot = 1 - state.confirmed_slot
    next_state = state.next(trial_slot=slot, trial_sequence=sequence, attempts=ATTEMPTS)
    write_slot(directory / SLOTS[slot], data)
    publish(directory, current, next_state)
    return next_state


def validate_kernel(payload):
    """Match the UEFI loader's page-aligned kernel header and checksum checks."""
    offsets = [at for at in range(0, len(payload) - KERNEL_HEADER.size + 1, 4096)
               if int.from_bytes(payload[at:at + 8], "little") == KERNEL_MAGIC]
    if len(offsets) != 1:
        raise ValueError("kernel must have one page-aligned header")
    at = offsets[0]
    _, version, size, arch, flags, file_size, memory, entry, checksum, reserved = KERNEL_HEADER.unpack_from(payload, at)
    if (version != 1 or size != KERNEL_HEADER.size or arch != 1 or flags or
            file_size != len(payload) or not file_size <= memory <= MAX_PAYLOAD or entry or reserved):
        raise ValueError("invalid kernel header")
    value = 0x811c9dc5
    for i, byte in enumerate(payload):
        value = ((value ^ (0 if at + 48 <= i < at + 52 else byte)) * 0x01000193) & 0xffffffff
    if value != checksum:
        raise ValueError("invalid kernel checksum")


def sync_directory(directory):
    fd = os.open(directory, os.O_RDONLY | os.O_DIRECTORY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def write_new(path, data):
    with path.open("xb") as f:
        f.write(data)
        f.flush()
        os.fsync(f.fileno())
    sync_directory(path.parent)
    if path.read_bytes() != data:
        raise OSError("file readback failed")


def write_slot(path, data):
    # The caller selects the inactive slot before replacing it.
    with tempfile.NamedTemporaryFile(dir=path.parent, prefix=".slot-", delete=False) as f:
        temporary = Path(f.name)
        try:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
        except BaseException:
            temporary.unlink(missing_ok=True)
            raise
    try:
        if temporary.read_bytes() != data:
            raise OSError("slot readback failed")
        os.replace(temporary, path)
        sync_directory(path.parent)
        if path.read_bytes() != data:
            raise OSError("published slot readback failed")
    finally:
        temporary.unlink(missing_ok=True)


def publish(directory, current, state):
    path = directory / RECORDS[1 - current]
    encoded = state.encode()
    # Fixed-size writes match the firmware protocol. Never overwrite the
    # currently selected record.
    with path.open("r+b") as f:
        if f.seek(0, os.SEEK_END) != len(encoded):
            raise ValueError("inactive boot record must already have the correct size")
        f.seek(0)
        f.write(encoded)
        f.flush()
        os.fsync(f.fileno())
    if path.read_bytes() != encoded:
        raise OSError("boot record readback failed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--directory", type=Path, required=True, help="AETHER directory on the ESP")
    sub = parser.add_subparsers(dest="command", required=True)
    for command in ("init", "stage"):
        p = sub.add_parser(command)
        p.add_argument("--public-key", type=Path, required=True)
        p.add_argument("package", type=Path)
    p = sub.add_parser("stage-afs", help="stage a signed candidate from a validated AFS image")
    p.add_argument("--public-key", type=Path, required=True)
    p.add_argument("afs_image", type=Path)
    p = sub.add_parser("confirm")
    p.add_argument("--public-key", type=Path, required=True)
    p.add_argument("--sequence", type=int, required=True)
    p.add_argument("--healthy", action="store_true", required=True,
                   help="acknowledge that the trial passed external health checks")
    sub.add_parser("inspect")
    args = parser.parse_args()
    try:
        directory = args.directory
        if args.command == "init":
            key = public_key(args.public_key)
            sequence, data = checked_package(key, args.package, 0)
            directory.mkdir(parents=True, exist_ok=True)
            if any((directory / name).exists() for name in (*SLOTS, *RECORDS)):
                raise ValueError("boot slot files already exist")
            state = State(1, sequence, 0, 0, NONE, 0)
            write_new(directory / SLOTS[0], data)
            for name in RECORDS:
                write_new(directory / name, state.encode())
        else:
            current, state = read_state(directory)
            if args.command == "stage":
                state = stage_data(directory, public_key(args.public_key),
                                   read_package(args.package))
            elif args.command == "stage-afs":
                state = stage_data(directory, public_key(args.public_key),
                                   candidate_from_afs(args.afs_image))
            elif args.command == "confirm":
                if (state.trial_slot == NONE or state.attempts == ATTEMPTS or
                        args.sequence != state.trial_sequence):
                    raise ValueError("no matching started trial")
                sequence, _ = checked_package(public_key(args.public_key),
                    directory / SLOTS[state.trial_slot], state.confirmed_sequence)
                if sequence != args.sequence:
                    raise ValueError("trial package sequence mismatch")
                next_state = state.next(confirmed_slot=state.trial_slot,
                    confirmed_sequence=sequence, trial_slot=NONE, trial_sequence=0, attempts=0)
                publish(directory, current, next_state)
                state = next_state
        print(state)
    except (ValueError, OSError) as error:
        parser.exit(1, f"boot slots: {error}\n")


if __name__ == "__main__":
    main()
