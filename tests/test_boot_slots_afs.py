#!/usr/bin/env python3
"""Exercise the offline AFS-to-UEFI-slot update bridge with disposable files."""
from pathlib import Path
import struct
import hashlib
import sys
import tempfile
import unittest

from cryptography.hazmat.primitives.asymmetric import rsa

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import afs
import boot_slots as slots
import update_package


def kernel_payload(size=70000):
    payload = bytearray(size)
    at = 4096
    slots.KERNEL_HEADER.pack_into(payload, at, slots.KERNEL_MAGIC, 1,
        slots.KERNEL_HEADER.size, 1, 0, size, size, 0, 0, 0)
    checksum = 0x811c9dc5
    for index, byte in enumerate(payload):
        checksum = ((checksum ^ (0 if at + 48 <= index < at + 52 else byte)) *
                    0x01000193) & 0xffffffff
    struct.pack_into("<I", payload, at + 48, checksum)
    return bytes(payload)


class AFSCandidateTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="aether-slot-afs-")
        self.work = Path(self.temp.name)
        self.key = rsa.generate_private_key(public_exponent=65537, key_size=2048)

    def tearDown(self):
        self.temp.cleanup()

    def make_afs(self, name, data):
        image = self.work / name
        afs.format_image(image, 2 * 1024 * 1024)
        source = self.work / (name + ".candidate")
        source.write_bytes(data)
        afs.put_file(image, "candidate.pkg", source)
        return image

    def make_chunked_afs(self, name, data, corrupt=False):
        image = self.work / name
        afs.format_image(image, 2 * 1024 * 1024)
        descriptor = b"AETHSTG1" + struct.pack("<Q", len(data)) + hashlib.sha256(data).digest()
        source = self.work / (name + ".descriptor")
        source.write_bytes(descriptor)
        afs.put_file(image, "candidate.pkg", source)
        for index, offset in enumerate(range(0, len(data), 65536)):
            part = data[offset:offset + 65536]
            if corrupt and index == 0:
                part = bytes([part[0] ^ 1]) + part[1:]
            source = self.work / (name + f".chunk{index}")
            source.write_bytes(part)
            afs.put_file(image, f"candidate.{index}", source)
        return image

    def make_slots(self):
        directory = self.work / "esp" / "AETHER"
        directory.mkdir(parents=True)
        initial = update_package.pack(self.key, 41, "kernel", "kernel", kernel_payload(8192))
        (directory / slots.SLOTS[0]).write_bytes(initial)
        record = slots.State(1, 41, 0, 0, slots.NONE, 0).encode()
        for name in slots.RECORDS:
            (directory / name).write_bytes(record)
        return directory

    def test_chunked_candidate_stages_signed_kernel(self):
        candidate = update_package.pack(self.key, 42, "kernel", "kernel", kernel_payload())
        image = self.make_chunked_afs("candidate.afs", candidate)
        directory = self.make_slots()
        extracted = slots.candidate_from_afs(image)
        self.assertEqual(extracted, candidate)
        state = slots.stage_data(directory, self.key.public_key(), extracted)
        self.assertEqual(state, slots.State(2, 41, 42, 0, 1, slots.ATTEMPTS))
        self.assertEqual((directory / slots.SLOTS[1]).read_bytes(), candidate)
        self.assertEqual(slots.read_state(directory)[1], state)

    def test_corrupt_or_incomplete_candidate_leaves_slots_untouched(self):
        candidate = update_package.pack(self.key, 42, "kernel", "kernel", kernel_payload())
        image = self.make_chunked_afs("candidate.afs", candidate, corrupt=True)
        directory = self.make_slots()
        before = {p.name: p.read_bytes() for p in directory.iterdir()}
        with self.assertRaisesRegex(ValueError, "digest mismatch"):
            slots.candidate_from_afs(image)
        self.assertEqual({p.name: p.read_bytes() for p in directory.iterdir()}, before)

        marker = self.work / "incomplete"
        marker.write_bytes(b"AETHBAD1" + bytes(40))
        incomplete = self.make_afs("incomplete.afs", marker.read_bytes())
        with self.assertRaisesRegex(ValueError, "incomplete"):
            slots.candidate_from_afs(incomplete)
        self.assertEqual({p.name: p.read_bytes() for p in directory.iterdir()}, before)


if __name__ == "__main__":
    unittest.main()
