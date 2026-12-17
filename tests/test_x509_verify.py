#!/usr/bin/env python3
"""Exercise the restricted native certificate path against independently signed fixtures."""
import ctypes as c
from datetime import datetime, timedelta, timezone
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa
from cryptography.x509.oid import ExtendedKeyUsageOID, NameOID, ObjectIdentifier
from x509_support import Auth, initialize

ROOT = Path(__file__).resolve().parents[1]
lib = c.CDLL(str(ROOT / "build/libaether-x509-test.so"))
NOW = datetime(2026, 12, 17, 12, tzinfo=timezone.utc)
UTC = int(NOW.strftime("%Y%m%d%H%M%S"))


class Store(c.Structure):
    _fields_ = [("bundle", c.c_void_p), ("length", c.c_size_t), ("utc", c.c_uint64),
                ("selected", Auth)]


lib.aether_x509_store_init.argtypes = [c.POINTER(Store), c.c_void_p, c.c_size_t, c.c_uint64]
lib.aether_x509_store_init.restype = c.c_bool
lib.aether_x509_store_chain.argtypes = [c.POINTER(Store), c.c_char_p, c.c_void_p, c.c_size_t]
lib.aether_x509_store_chain.restype = c.c_bool
lib.aether_x509_store_signature.argtypes = [c.POINTER(Store), c.c_uint16, c.c_void_p, c.c_size_t,
                                           c.c_void_p, c.c_size_t]
lib.aether_x509_store_signature.restype = c.c_bool
lib.aether_x509_anchor_supported.argtypes = [c.c_void_p, c.c_size_t]
lib.aether_x509_anchor_supported.restype = c.c_bool


def bundle(*certs):
    return b"ATB1" + len(certs).to_bytes(2, "big") + b"\0\0" + b"".join(
        len(raw).to_bytes(3, "big") + raw for raw in map(der, certs))


def der(cert):
    return cert.public_bytes(serialization.Encoding.DER)


def entries(*certs):
    return b"".join(len(raw).to_bytes(3, "big") + raw + b"\0\0" for raw in map(der, certs))


def name(text):
    return x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, text)])


def issue(subject, issuer, public, signer, serial, *, ca=False, path=None, dns=(),
          usage=True, eku=None, start=NOW-timedelta(days=1), end=NOW+timedelta(days=1),
          extra=()):
    builder = (x509.CertificateBuilder().subject_name(name(subject)).issuer_name(name(issuer))
               .public_key(public.public_key()).serial_number(serial)
               .not_valid_before(start).not_valid_after(end)
               .add_extension(x509.BasicConstraints(ca, path), critical=True))
    if usage:
        builder = builder.add_extension(x509.KeyUsage(digital_signature=not ca,
            content_commitment=False, key_encipherment=False, data_encipherment=False,
            key_agreement=False, key_cert_sign=ca, crl_sign=ca,
            encipher_only=False, decipher_only=False), critical=True)
    if dns:
        builder = builder.add_extension(x509.SubjectAlternativeName([x509.DNSName(s) for s in dns]),
                                        critical=False)
    if eku is not None:
        builder = builder.add_extension(x509.ExtendedKeyUsage(eku), critical=False)
    for extension, critical in extra:
        builder = builder.add_extension(extension, critical=critical)
    return builder.sign(signer, hashes.SHA256())


class X509Tests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.root_key, cls.ca_key, cls.leaf_key = (
            rsa.generate_private_key(public_exponent=65537, key_size=2048) for _ in range(3))
        cls.root = issue("Root", "Root", cls.root_key, cls.root_key, 1, ca=True, path=1)
        cls.ca = issue("Intermediate", "Root", cls.ca_key, cls.root_key, 2, ca=True, path=0)
        cls.leaf = issue("ignored.example", "Intermediate", cls.leaf_key, cls.ca_key, 3,
                         dns=("www.example.test", "*.sub.example.test"),
                         eku=(ExtendedKeyUsageOID.SERVER_AUTH,))

    def check(self, raw, host=b"www.example.test", root=None, utc=UTC):
        auth = initialize(lib, der(root or self.root), utc)
        ok = lib.aether_x509_chain(c.byref(auth), host, raw, len(raw))
        return ok, auth

    def test_valid_chain_and_signature(self):
        for raw in (entries(self.leaf, self.ca), entries(self.leaf, self.ca, self.root)):
            ok, auth = self.check(raw, b"WWW.Example.Test")
            self.assertTrue(ok)
            message = b"TLS CertificateVerify data"
            signature = self.leaf_key.sign(message, padding.PSS(
                mgf=padding.MGF1(hashes.SHA256()), salt_length=32), hashes.SHA256())
            self.assertTrue(lib.aether_x509_signature(c.byref(auth), 0x0804, message,
                                                     len(message), signature, len(signature)))
            self.assertFalse(lib.aether_x509_signature(c.byref(auth), 0x0805, message,
                                                      len(message), signature, len(signature)))
            self.assertFalse(lib.aether_x509_signature(c.byref(auth), 0x0804, b"bad",
                                                      3, signature, len(signature)))
            bad = entries(self.leaf, self.ca)[:-1]
            self.assertFalse(lib.aether_x509_chain(c.byref(auth), b"www.example.test", bad, len(bad)))
            self.assertFalse(auth.verified)
            self.assertFalse(lib.aether_x509_signature(c.byref(auth), 0x0804, message,
                                                      len(message), signature, len(signature)))

    def test_dns_identity(self):
        raw = entries(self.leaf, self.ca)
        for host in (b"www.example.test", b"one.sub.example.test"):
            self.assertTrue(self.check(raw, host)[0], host)
        for host in (b"ignored.example", b"sub.example.test", b"a.b.sub.example.test",
                     b"www.example.test.evil", b"127.0.0.1", b"*.sub.example.test", b"bad..test"):
            self.assertFalse(self.check(raw, host)[0], host)

    def test_time_and_trust(self):
        raw = entries(self.leaf, self.ca)
        self.assertFalse(self.check(raw, utc=20261215120000)[0])
        self.assertFalse(self.check(raw, utc=20261219120000)[0])
        other = issue("Root", "Root", self.leaf_key, self.leaf_key, 4, ca=True, path=1)
        self.assertFalse(self.check(raw, root=other)[0])
        restricted = issue("Root", "Root", self.root_key, self.root_key, 5, ca=True, path=0)
        self.assertFalse(self.check(raw, root=restricted)[0])
        no_usage = issue("Intermediate", "Root", self.ca_key, self.root_key, 6,
                         ca=True, path=0, usage=False)
        self.assertFalse(self.check(entries(self.leaf, no_usage))[0])

    def test_rejects_unhandled_constraints_and_usage(self):
        for options in (
            {"eku": (ExtendedKeyUsageOID.CLIENT_AUTH,)},
            {"start": NOW+timedelta(hours=1)},
            {"end": NOW-timedelta(hours=1)},
            {"ca": True, "path": 0},
            {"extra": ((x509.UnrecognizedExtension(ObjectIdentifier("1.2.3.4"), b"\x05\x00"), True),)},
            {"extra": ((x509.NameConstraints([x509.DNSName("example.test")], None), False),)},
        ):
            with self.subTest(options=options):
                leaf = issue("leaf", "Intermediate", self.leaf_key, self.ca_key, 10,
                             dns=("www.example.test",), **options)
                self.assertFalse(self.check(entries(leaf, self.ca))[0])

    def test_malformed_and_reordered_chain(self):
        raw = entries(self.leaf, self.ca)
        corrupted = bytearray(der(self.leaf))
        corrupted[-1] ^= 1
        broken = len(corrupted).to_bytes(3, "big") + corrupted + b"\0\0" + entries(self.ca)
        for candidate in (b"", raw[:-1], raw+b"\0", broken, entries(self.ca, self.leaf),
                          entries(self.leaf, self.ca, self.ca), b"\xff\xff\xff"+raw[3:],
                          raw[:3]+b"\x30\x80"+raw[5:]):
            self.assertFalse(self.check(candidate)[0])

    def test_store_selection_and_malformed_bundles(self):
        other = issue("Root", "Root", self.leaf_key, self.leaf_key, 20, ca=True, path=1)
        good = bundle(other, self.root)
        store = Store()
        self.assertTrue(lib.aether_x509_anchor_supported(der(self.root), len(der(self.root))))
        self.assertFalse(lib.aether_x509_anchor_supported(der(self.leaf), len(der(self.leaf))))
        self.assertTrue(lib.aether_x509_store_init(c.byref(store), good, len(good), UTC))
        raw = entries(self.leaf, self.ca)
        self.assertTrue(lib.aether_x509_store_chain(c.byref(store), b"www.example.test", raw, len(raw)))
        message = b"certificate verify"
        sig = self.leaf_key.sign(message, padding.PSS(mgf=padding.MGF1(hashes.SHA256()), salt_length=32), hashes.SHA256())
        self.assertTrue(lib.aether_x509_store_signature(c.byref(store), 0x0804, message, len(message), sig, len(sig)))
        self.assertFalse(lib.aether_x509_store_chain(c.byref(store), b"wrong.test", raw, len(raw)))
        self.assertFalse(lib.aether_x509_store_signature(c.byref(store), 0x0804, message, len(message), sig, len(sig)))
        for invalid in (b"", good[:-1], good+b"x", b"XXXX"+good[4:], bundle(self.leaf),
                        good[:6]+b"\1\0"+good[8:]):
            self.assertFalse(lib.aether_x509_store_init(c.byref(store), invalid, len(invalid), UTC))

    def test_bundle_builder(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)
            source, output = path / "roots.pem", path / "roots.atb"
            source.write_bytes(self.root.public_bytes(serialization.Encoding.PEM) * 2)
            command = [sys.executable, ROOT / "tools/build-trust-bundle.py", source, output]
            subprocess.run(command, check=True, stdout=subprocess.DEVNULL)
            self.assertEqual(output.read_bytes(), bundle(self.root))
            self.assertNotEqual(subprocess.run(command, capture_output=True).returncode, 0)
            source.write_bytes(self.leaf.public_bytes(serialization.Encoding.PEM))
            output.unlink()
            self.assertNotEqual(subprocess.run(command, capture_output=True).returncode, 0)
            self.assertFalse(output.exists())


if __name__ == "__main__":
    unittest.main()
