#!/usr/bin/env python3
"""Differential tests for the signed update format and native verifier."""
import ctypes as c
import hashlib
from pathlib import Path
import sys
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import update_package as package
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa

lib = c.CDLL(str(ROOT / "build/libaether-update-test.so"))


class Key(c.Structure):
    _fields_ = [("length", c.c_size_t), ("modulus", c.c_uint8 * 512)]


lib.aether_rsa_public_set.argtypes = [c.POINTER(Key), c.c_void_p, c.c_size_t, c.c_uint32]
lib.aether_rsa_public_set.restype = c.c_bool
lib.aether_update_begin.argtypes = [c.c_void_p, c.c_void_p, c.c_void_p, c.POINTER(Key), c.c_uint64]
lib.aether_update_begin.restype = c.c_int
lib.aether_update_feed.argtypes = [c.c_void_p, c.c_void_p, c.c_size_t]
lib.aether_update_feed.restype = c.c_int
lib.aether_update_finish.argtypes = [c.c_void_p]
lib.aether_update_finish.restype = c.c_int


class ManifestTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.private = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        cls.public = cls.private.public_key()
        modulus = cls.public.public_numbers().n.to_bytes(256, "big")
        cls.key = Key()
        assert lib.aether_rsa_public_set(c.byref(cls.key), modulus, 256, 65537)
        cls.payload = bytes(range(256)) * 37
        cls.package = package.pack(cls.private, 42, "aex", "editor", cls.payload)

    def begin(self, data, floor=41, key=None):
        # Opaque, aligned storage larger than the native verifier structure.
        state = (c.c_uint64 * 512)()
        status = lib.aether_update_begin(state, data[:96], data[96:352],
                                        c.byref(key or self.key), floor)
        return state, status

    def test_stream_and_interoperability(self):
        self.assertEqual(package.verify(self.public, self.package, 41), (42, 2, "editor", len(self.payload)))
        state, status = self.begin(self.package)
        self.assertEqual(status, 0)
        for at in range(0, len(self.payload), 113):
            part = self.payload[at:at+113]
            self.assertEqual(lib.aether_update_feed(state, part, len(part)), 0)
        self.assertEqual(lib.aether_update_finish(state), 0)
        self.assertEqual(lib.aether_update_finish(state), 4)

    def test_signature_rollback_and_key(self):
        self.assertEqual(self.begin(self.package, 42)[1], 3)
        self.assertEqual(self.begin(self.package, 43)[1], 3)
        altered = bytearray(self.package)
        altered[100] ^= 1
        self.assertEqual(self.begin(bytes(altered))[1], 2)
        altered = bytearray(self.package)
        altered[64] ^= 1
        self.assertEqual(self.begin(bytes(altered))[1], 2)
        other = rsa.generate_private_key(public_exponent=65537, key_size=2048)
        key = Key()
        self.assertTrue(lib.aether_rsa_public_set(c.byref(key),
            other.public_key().public_numbers().n.to_bytes(256, "big"), 256, 65537))
        self.assertEqual(self.begin(self.package, key=key)[1], 2)
        for data, floor in ((bytes(altered), 0), (self.package, 42)):
            with self.assertRaises(ValueError):
                package.verify(self.public, data, floor)

    def test_length_and_digest(self):
        state, status = self.begin(self.package)
        self.assertEqual(status, 0)
        self.assertEqual(lib.aether_update_feed(state, self.payload[:-1], len(self.payload)-1), 0)
        self.assertEqual(lib.aether_update_finish(state), 4)
        state, _ = self.begin(self.package)
        self.assertEqual(lib.aether_update_feed(state, self.payload+b"x", len(self.payload)+1), 4)
        self.assertEqual(lib.aether_update_finish(state), 4)
        state, _ = self.begin(self.package)
        changed = bytes([self.payload[0] ^ 1]) + self.payload[1:]
        self.assertEqual(lib.aether_update_feed(state, changed, len(changed)), 0)
        self.assertEqual(lib.aether_update_finish(state), 5)
        for data in (self.package[:-1], self.package+b"x", self.package[:80]):
            with self.assertRaises(ValueError):
                package.verify(self.public, data, 0)

    def test_signed_malformed_headers(self):
        for offset, replacement in ((0, b"BAD"), (8, b"\x02"), (12, b"\x02"),
                (16, bytes(8)), (24, bytes(8)), (32, b"\x03"), (36, b"\x01"),
                (40, b"/"), (47, b"x"), (40, b"x"*24)):
            with self.subTest(offset=offset):
                header = bytearray(self.package[:96])
                header[offset:offset+len(replacement)] = replacement
                header = bytes(header)
                signature = self.private.sign(header, package.PSS, hashes.SHA256())
                self.assertEqual(self.begin(header+signature)[1], 1)
                with self.assertRaises(ValueError):
                    package.verify(self.public, header+signature+self.payload, 0)

    def test_cli_round_trip_and_no_overwrite(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            private, public = root / "private.pem", root / "public.pem"
            private.write_bytes(self.private.private_bytes(serialization.Encoding.PEM,
                serialization.PrivateFormat.PKCS8, serialization.NoEncryption()))
            private.chmod(0o600)
            public.write_bytes(self.public.public_bytes(serialization.Encoding.PEM,
                serialization.PublicFormat.SubjectPublicKeyInfo))
            payload, output = root / "payload", root / "update.pkg"
            payload.write_bytes(self.payload)
            cli = [sys.executable, str(ROOT / "tools/update_package.py")]
            create = [*cli, "pack", "--private-key", str(private), "--sequence", "42",
                      "--kind", "aex", "--target", "editor", "--payload", str(payload),
                      "--output", str(output)]
            subprocess.run(create, check=True, capture_output=True)
            original = output.read_bytes()
            self.assertNotEqual(subprocess.run(create, capture_output=True).returncode, 0)
            self.assertEqual(output.read_bytes(), original)
            verify = [*cli, "verify", "--public-key", str(public), "--installed-sequence"]
            subprocess.run([*verify, "41", str(output)], check=True, capture_output=True)
            self.assertNotEqual(subprocess.run([*verify, "42", str(output)],
                                               capture_output=True).returncode, 0)
            state, status = self.begin(original)
            self.assertEqual(status, 0)
            self.assertEqual(lib.aether_update_feed(state, self.payload, len(self.payload)), 0)
            self.assertEqual(lib.aether_update_finish(state), 0)

    def test_kernel_target_and_limits(self):
        signed = package.pack(self.private, 1, "kernel", "kernel", b"kernel")
        self.assertEqual(self.begin(signed, 0)[1], 0)
        for kind, target, payload in (("kernel", "other", b"x"), ("aex", "../x", b"x"),
                                      ("aex", "editor", b"")):
            with self.assertRaises(ValueError):
                package.pack(self.private, 1, kind, target, payload)


if __name__ == "__main__":
    unittest.main()
