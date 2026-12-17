#!/usr/bin/env python3
"""Compare public RSA verification with the host cryptography implementation."""
import ctypes as c
import hashlib
from pathlib import Path
import unittest

from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric import padding, rsa

ROOT = Path(__file__).resolve().parents[1]
lib = c.CDLL(str(ROOT / "build/libaether-rsa-test.so"))


class Key(c.Structure):
    _fields_ = [("length", c.c_size_t), ("modulus", c.c_uint8 * 512)]


lib.aether_rsa_public_set.argtypes = [c.POINTER(Key), c.c_void_p, c.c_size_t, c.c_uint32]
lib.aether_rsa_public_set.restype = c.c_bool
for name in ("pkcs1", "pss"):
    fn = getattr(lib, "aether_rsa_verify_" + name + "_sha256")
    fn.argtypes = [c.POINTER(Key), c.c_void_p, c.c_void_p, c.c_size_t]
    fn.restype = c.c_bool


class RsaTests(unittest.TestCase):
    def test_signatures(self):
        for bits in (2048, 3072, 4096):
            with self.subTest(bits=bits):
                private = rsa.generate_private_key(public_exponent=65537, key_size=bits)
                modulus = private.public_key().public_numbers().n.to_bytes(bits // 8, "big")
                key = Key()
                self.assertTrue(lib.aether_rsa_public_set(c.byref(key), modulus, len(modulus), 65537))
                message = b"AETHER public signature verification"
                digest = hashlib.sha256(message).digest()
                for name, scheme in (
                    ("pkcs1", padding.PKCS1v15()),
                    ("pss", padding.PSS(mgf=padding.MGF1(hashes.SHA256()), salt_length=32)),
                ):
                    signature = private.sign(message, scheme, hashes.SHA256())
                    verify = getattr(lib, "aether_rsa_verify_" + name + "_sha256")
                    self.assertTrue(verify(c.byref(key), digest, signature, len(signature)))
                    self.assertFalse(verify(c.byref(key), bytes(32), signature, len(signature)))
                    self.assertFalse(verify(c.byref(key), digest, signature[:-1], len(signature)-1))
                    bad = bytes([signature[0] ^ 1]) + signature[1:]
                    self.assertFalse(verify(c.byref(key), digest, bad, len(bad)))
                    self.assertFalse(verify(c.byref(key), digest, modulus, len(modulus)))
                wrong = private.sign(message, padding.PSS(mgf=padding.MGF1(hashes.SHA256()),
                                     salt_length=20), hashes.SHA256())
                self.assertFalse(lib.aether_rsa_verify_pss_sha256(c.byref(key), digest, wrong, len(wrong)))

    def test_rejects_unsupported_keys(self):
        key = Key()
        for modulus, exponent in ((bytes(256), 65537), (b"\x80" + bytes(255), 65537),
                                  (b"\xff" * 128, 65537), (b"\xff" * 256, 3)):
            self.assertFalse(lib.aether_rsa_public_set(c.byref(key), modulus, len(modulus), exponent))
            self.assertEqual(key.length, 0)


if __name__ == "__main__":
    unittest.main()
