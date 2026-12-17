#!/usr/bin/env python3
"""Compare the freestanding crypto code with Python's independent hash/HMAC implementation."""
import ctypes as c
import hashlib
import hmac
from pathlib import Path
import random
import unittest
try:
    from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
    from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
    from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat
except ImportError:
    ChaCha20Poly1305 = None

ROOT = Path(__file__).resolve().parents[1]
lib = c.CDLL(str(ROOT / "build/libaether-crypto-test.so"))
ptr, size = c.c_void_p, c.c_size_t
for name, args in {
    "aether_sha256_hash": [ptr, size, ptr],
    "aether_hmac_sha256": [ptr, size, ptr, size, ptr],
    "aether_hkdf_sha256_extract": [ptr, size, ptr, size, ptr],
    "aether_hkdf_sha256_expand": [ptr, ptr, size, ptr, size],
    "aether_tls13_handshake": [ptr, ptr, ptr],
    "aether_tls13_application": [ptr, ptr, ptr],
    "aether_tls13_finished": [ptr, ptr, ptr],
    "aether_tls13_traffic_update": [ptr, ptr],
    "aether_chacha20_poly1305_seal": [ptr, ptr, ptr, size, ptr, size, ptr, ptr],
    "aether_chacha20_poly1305_open": [ptr, ptr, ptr, size, ptr, size, ptr, ptr],
    "aether_tls13_record_init": [ptr, ptr],
    "aether_tls13_record_seal": [ptr, c.c_uint8, ptr, size, size, ptr, size, ptr],
    "aether_tls13_record_open": [ptr, ptr, size, ptr, ptr],
    "aether_x25519": [ptr, ptr, ptr],
    "aether_x25519_public": [ptr, ptr],
}.items():
    function = getattr(lib, name)
    function.argtypes, function.restype = args, c.c_bool


def buffer(data):
    return c.create_string_buffer(data, max(1, len(data)))


def call_output(function, args, length):
    result = c.create_string_buffer(max(1, length))
    if not function(*args, result):
        raise AssertionError("C function rejected valid inputs")
    return result.raw[:length]


def x25519_output(function, *args):
    result = c.create_string_buffer(32)
    if not function(result, *args):
        raise AssertionError("X25519 rejected a valid peer")
    return result.raw


def mac(key, data):
    return hmac.digest(key, data, "sha256")


def expand(key, info, length):
    output, previous = b"", b""
    for index in range(1, (length + 31) // 32 + 1):
        previous = mac(key, previous + info + bytes([index]))
        output += previous
    return output[:length]


def label(secret, name, context, length=32):
    label_bytes = b"tls13 " + name
    info = (length.to_bytes(2, "big") + bytes([len(label_bytes)]) + label_bytes
            + bytes([len(context)]) + context)
    return expand(secret, info, length)


class Record(c.Structure):
    _fields_ = [("key", c.c_uint8 * 32), ("iv", c.c_uint8 * 12),
                ("sequence", c.c_uint64), ("active", c.c_bool)]


class CryptoComparison(unittest.TestCase):
    def test_hash_hmac_hkdf(self):
        rng = random.Random(0xAE7E12)
        for length in (0, 1, 55, 56, 63, 64, 65, 127, 128, 129, 1024, 4097):
            data = rng.randbytes(length)
            key = rng.randbytes(length)
            db, kb = buffer(data), buffer(key)
            self.assertEqual(call_output(lib.aether_sha256_hash, (db, len(data)), 32),
                             hashlib.sha256(data).digest())
            expected = mac(key, data)
            self.assertEqual(call_output(lib.aether_hmac_sha256, (kb, len(key), db, len(data)), 32), expected)
            self.assertEqual(call_output(lib.aether_hkdf_sha256_extract, (kb, len(key), db, len(data)), 32),
                             expected)
        key, info = rng.randbytes(32), rng.randbytes(77)
        for length in (0, 1, 31, 32, 33, 42, 255, 8160):
            out = c.create_string_buffer(max(1, length))
            self.assertTrue(lib.aether_hkdf_sha256_expand(buffer(key), buffer(info), len(info), out, length))
            self.assertEqual(out.raw[:length], expand(key, info, length))

    def test_tls_schedule(self):
        rng = random.Random(0x71313)
        empty = hashlib.sha256(b"").digest()
        early = mac(bytes(32), bytes(32))
        for _ in range(32):
            shared, transcript, finished_hash = (rng.randbytes(32) for _ in range(3))
            handshake = mac(label(early, b"derived", empty), shared)
            main = mac(label(handshake, b"derived", empty), bytes(32))
            expected = (label(handshake, b"c hs traffic", transcript)
                        + label(handshake, b"s hs traffic", transcript) + main)
            result = c.create_string_buffer(96)
            self.assertTrue(lib.aether_tls13_handshake(buffer(shared), buffer(transcript), result))
            self.assertEqual(result.raw, expected)
            expected_app = (label(main, b"c ap traffic", finished_hash)
                            + label(main, b"s ap traffic", finished_hash)
                            + label(main, b"exp master", finished_hash))
            self.assertTrue(lib.aether_tls13_application(buffer(main), buffer(finished_hash), result))
            self.assertEqual(result.raw, expected_app)
            traffic = expected_app[32:64]
            self.assertEqual(call_output(lib.aether_tls13_finished, (buffer(traffic), buffer(transcript)), 32),
                             mac(label(traffic, b"finished", b""), transcript))
            self.assertEqual(call_output(lib.aether_tls13_traffic_update, (buffer(traffic),), 32),
                             label(traffic, b"traffic upd", b""))

    @unittest.skipIf(ChaCha20Poly1305 is None, "optional cryptography package unavailable")
    def test_aead_and_records(self):
        rng = random.Random(8439)
        for n in (0, 1, 15, 16, 17, 63, 64, 65, 255, 1024, 16384):
            for aad_length in (0, 1, 15, 16, 17, 32):
                key, nonce = rng.randbytes(32), rng.randbytes(12)
                aad, message = rng.randbytes(aad_length), rng.randbytes(n)
                cipher, tag = c.create_string_buffer(max(1, n)), c.create_string_buffer(16)
                self.assertTrue(lib.aether_chacha20_poly1305_seal(
                    buffer(key), buffer(nonce), buffer(aad), len(aad), buffer(message), n, cipher, tag))
                self.assertEqual(cipher.raw[:n] + tag.raw, ChaCha20Poly1305(key).encrypt(nonce, message, aad))
        secret = rng.randbytes(32)
        key, iv = label(secret, b"key", b""), label(secret, b"iv", b"", 12)
        sender, receiver = Record(), Record()
        self.assertTrue(lib.aether_tls13_record_init(c.byref(sender), buffer(secret)))
        self.assertTrue(lib.aether_tls13_record_init(c.byref(receiver), buffer(secret)))
        for sequence, (n, padding) in enumerate(((0, 0), (1, 15), (63, 1), (16384, 0))):
            message = rng.randbytes(n)
            output, written = c.create_string_buffer(16406), size()
            self.assertTrue(lib.aether_tls13_record_seal(
                c.byref(sender), 23, buffer(message), n, padding, output, len(output), c.byref(written)))
            nonce = bytes(a ^ b for a, b in zip(iv, sequence.to_bytes(12, "big")))
            header = output.raw[:5]
            expected = ChaCha20Poly1305(key).encrypt(nonce, message + bytes([23]) + bytes(padding), header)
            self.assertEqual(output.raw[5:written.value], expected)
            kind, count = c.c_uint8(), size()
            self.assertTrue(lib.aether_tls13_record_open(
                c.byref(receiver), output, written.value, c.byref(kind), c.byref(count)))
            self.assertEqual((kind.value, count.value, output.raw[5:5+n]), (23, n, message))

    @unittest.skipIf(ChaCha20Poly1305 is None, "optional cryptography package unavailable")
    def test_x25519(self):
        rng = random.Random(7748)
        for _ in range(64):
            private, peer = rng.randbytes(32), rng.randbytes(32)
            reference = X25519PrivateKey.from_private_bytes(private)
            peer_key = X25519PrivateKey.from_private_bytes(peer).public_key()
            peer_bytes = peer_key.public_bytes(Encoding.Raw, PublicFormat.Raw)
            self.assertEqual(x25519_output(lib.aether_x25519_public, buffer(private)),
                             reference.public_key().public_bytes(Encoding.Raw, PublicFormat.Raw))
            self.assertEqual(x25519_output(lib.aether_x25519, buffer(private), buffer(peer_bytes)),
                             reference.exchange(X25519PublicKey.from_public_bytes(peer_bytes)))
            arbitrary = rng.randbytes(32)
            self.assertEqual(x25519_output(lib.aether_x25519, buffer(private), buffer(arbitrary)),
                             reference.exchange(X25519PublicKey.from_public_bytes(arbitrary)))
        # The noncanonical encoding p + 9 and the high bit are accepted as u = 9.
        private = rng.randbytes(32)
        noncanonical = ((1 << 255) - 19 + 9 | (1 << 255)).to_bytes(32, "little")
        self.assertEqual(x25519_output(lib.aether_x25519, buffer(private), buffer(noncanonical)),
                         x25519_output(lib.aether_x25519_public, buffer(private)))


if __name__ == "__main__":
    unittest.main()
