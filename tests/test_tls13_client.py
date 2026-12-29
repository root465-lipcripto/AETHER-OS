#!/usr/bin/env python3
"""Interoperate with the host OpenSSL-backed TLS server. Test trust is pinned."""
import ctypes as c
from datetime import datetime, timezone
import hashlib
import hmac
from pathlib import Path
import socket
import ssl
import threading
import unittest

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding
from cryptography.hazmat.primitives.asymmetric import x25519
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from cryptography.x509.oid import ExtendedKeyUsageOID
from x509_support import initialize
from tls_fixture import make_certificates
import tempfile

ROOT = Path(__file__).resolve().parents[1]
lib = c.CDLL(str(ROOT / "build/libaether-tls-client-test.so"))
ptr, size = c.c_void_p, c.c_size_t
Chain = c.CFUNCTYPE(c.c_bool, ptr, c.c_char_p, ptr, size)
Signature = c.CFUNCTYPE(c.c_bool, ptr, c.c_uint16, ptr, size, ptr, size)


class Auth(c.Structure):
    _fields_ = [("user", ptr), ("chain", Chain), ("signature", Signature)]


for name, args in {
    "start": [ptr, c.c_char_p, ptr, Auth, ptr, size, ptr],
    "feed": [ptr, ptr, size],
    "finish": [ptr, ptr, size, ptr],
    "write": [ptr, ptr, size, ptr, size, ptr],
    "read": [ptr, ptr, size, ptr],
    "control": [ptr, ptr, size, ptr],
    "close": [ptr, ptr, size, ptr],
}.items():
    fn = getattr(lib, "aether_tls13_client_" + name)
    fn.argtypes, fn.restype = args, c.c_bool
lib.aether_tls13_client_clear.argtypes = [ptr]
lib.test_tls13_connected.argtypes = [ptr, ptr, ptr]
lib.test_tls13_connected.restype = c.c_bool


def buf(data):
    return c.create_string_buffer(data, max(1, len(data)))


def recv_exact(sock, n):
    data = bytearray()
    while len(data) < n:
        part = sock.recv(n - len(data))
        if not part:
            raise EOFError("TLS peer closed")
        data.extend(part)
    return bytes(data)


def recv_record(sock):
    header = recv_exact(sock, 5)
    length = int.from_bytes(header[3:5], "big")
    if length > 16640:
        raise ValueError("oversized TLS record")
    return header + recv_exact(sock, length)


def expand_label(secret, label, context, length):
    name = b"tls13 " + label
    info = length.to_bytes(2, "big") + bytes([len(name)]) + name + bytes([len(context)]) + context
    return hmac.digest(secret, info + b"\x01", "sha256")[:length]


class FragmentHandshake:
    """Reframe authenticated handshake data with independent AEAD for parser tests."""
    def __init__(self, entropy, hello, server_hello):
        p = server_hello[9:]
        at = 72
        while int.from_bytes(p[at:at+2], "big") != 51:
            at += 4 + int.from_bytes(p[at+2:at+4], "big")
        peer = x25519.X25519PublicKey.from_public_bytes(p[at+8:at+40])
        shared = x25519.X25519PrivateKey.from_private_bytes(entropy[64:]).exchange(peer)
        early = hmac.digest(bytes(32), bytes(32), "sha256")
        derived = expand_label(early, b"derived", hashlib.sha256(b"").digest(), 32)
        handshake = hmac.digest(derived, shared, "sha256")
        transcript = hashlib.sha256(hello[5:] + server_hello[5:]).digest()
        secret = expand_label(handshake, b"s hs traffic", transcript, 32)
        self.cipher = ChaCha20Poly1305(expand_label(secret, b"key", b"", 32))
        self.iv = expand_label(secret, b"iv", b"", 12)
        self.read_seq = self.write_seq = 0

    def nonce(self, sequence):
        return bytes(a ^ b for a, b in zip(self.iv, sequence.to_bytes(12, "big")))

    def split(self, record):
        plain = self.cipher.decrypt(self.nonce(self.read_seq), record[5:], record[:5])
        self.read_seq += 1
        content = plain.rstrip(b"\0")
        if not content or content[-1] != 22:
            raise ValueError("expected encrypted handshake")
        content = content[:-1]
        result = []
        for part in (content[:3], content[3:17], content[17:]):
            if not part:
                continue
            inner = part + b"\x16"
            header = b"\x17\x03\x03" + (len(inner) + 16).to_bytes(2, "big")
            result.append(header + self.cipher.encrypt(self.nonce(self.write_seq), inner, header))
            self.write_seq += 1
        return result




class ClientTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="tls-peer-")
        cls.ca, cls.cert, cls.key = make_certificates(Path(cls.temp.name))

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def exchange(self, hostname=b"localhost.test", reject_signature=False, tamper=None, fragment=False):
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.minimum_version = context.maximum_version = ssl.TLSVersion.TLSv1_3
        context.num_tickets = 0
        context.load_cert_chain(self.cert, self.key)
        client_sock, server_sock = socket.socketpair()
        client_sock.settimeout(10)
        server_sock.settimeout(10)
        server_errors = []

        def server():
            try:
                with context.wrap_socket(server_sock, server_side=True) as secure:
                    request = secure.recv(4096)
                    if request != b"GET / HTTP/1.1\r\nHost: localhost.test\r\n\r\n":
                        raise AssertionError(f"unexpected request {request!r}")
                    secure.sendall(b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nOK")
            except (OSError, ssl.SSLError, AssertionError) as error:
                server_errors.append(error)
            finally:
                server_sock.close()

        thread = threading.Thread(target=server)
        thread.start()
        client = c.create_string_buffer(40000)
        output = c.create_string_buffer(16406)
        written = size()
        verified = []
        leaf = []
        signature_evidence = []
        root_der = self.ca.public_bytes(serialization.Encoding.DER)
        utc = int(datetime.now(timezone.utc).strftime("%Y%m%d%H%M%S"))
        trust = initialize(lib, root_der, utc)

        def chain(_user, name, entries, length):
            try:
                raw = c.string_at(entries, length)
                certs = []
                at = 0
                while at < len(raw):
                    count = int.from_bytes(raw[at:at+3], "big")
                    at += 3
                    certs.append(x509.load_der_x509_certificate(raw[at:at+count]))
                    at += count
                    ext = int.from_bytes(raw[at:at+2], "big")
                    at += 2 + ext
                if at != len(raw) or len(certs) != 2 or certs[1] != self.ca:
                    return False
                cert = certs[0]
                if cert.issuer != self.ca.subject or cert.extensions.get_extension_for_class(
                        x509.BasicConstraints).value.ca:
                    return False
                if not self.ca.extensions.get_extension_for_class(x509.BasicConstraints).value.ca:
                    return False
                now = datetime.now(timezone.utc)
                for certificate in certs:
                    not_before = getattr(certificate, "not_valid_before_utc", None)
                    not_after = getattr(certificate, "not_valid_after_utc", None)
                    if not_before is None:
                        not_before = certificate.not_valid_before.replace(tzinfo=timezone.utc)
                    if not_after is None:
                        not_after = certificate.not_valid_after.replace(tzinfo=timezone.utc)
                    if not_before > now or now > not_after:
                        return False
                names = cert.extensions.get_extension_for_class(x509.SubjectAlternativeName).value
                if name.decode() not in names.get_values_for_type(x509.DNSName):
                    return False
                if ExtendedKeyUsageOID.SERVER_AUTH not in cert.extensions.get_extension_for_class(x509.ExtendedKeyUsage).value:
                    return False
                self.ca.public_key().verify(cert.signature, cert.tbs_certificate_bytes,
                                            padding.PKCS1v15(), cert.signature_hash_algorithm)
                if not lib.aether_x509_chain(c.byref(trust), name, entries, length):
                    return False
                leaf.append(cert)
                verified.append(hashlib.sha256(raw).digest())
                return True
            except Exception:
                return False

        def signature(_user, scheme, data, data_len, sig, sig_len):
            try:
                message, signed = c.string_at(data, data_len), c.string_at(sig, sig_len)
                if reject_signature or scheme != 0x0804 or not leaf:
                    return False
                leaf[0].public_key().verify(signed, message,
                    padding.PSS(mgf=padding.MGF1(hashes.SHA256()), salt_length=32), hashes.SHA256())
                if not lib.aether_x509_signature(c.byref(trust), scheme, data, data_len, sig, sig_len):
                    return False
                signature_evidence.append(hashlib.sha256(message + signed).digest())
                return True
            except Exception:
                return False

        chain_cb, sig_cb = Chain(chain), Signature(signature)
        auth = Auth(None, chain_cb, sig_cb)
        entropy = bytes(range(96))  # Test fixture only.
        records = []
        result = False
        try:
            self.assertTrue(lib.aether_tls13_client_start(
                client, hostname, buf(entropy), auth, output, len(output), c.byref(written)))
            hello = output.raw[:written.value]
            client_sock.sendall(hello)
            changed = False
            reframer = None
            while c.cast(client, c.POINTER(c.c_int))[0] != 6:  # SEND_FINISHED
                record = recv_record(client_sock)
                records.append(record)
                if tamper == "hello" and record[0] == 22:
                    record = record[:44] + bytes([record[44] ^ 1]) + record[45:]
                elif tamper == "cipher" and record[0] == 23:
                    record = record[:-1] + bytes([record[-1] ^ 1])
                if fragment and record[0] == 22 and not changed:
                    reframer = FragmentHandshake(entropy, hello, record)
                    payload = record[5:]
                    chunks = (payload[:3], payload[3:17], payload[17:])
                    for chunk in chunks:
                        part = buf(record[:3] + len(chunk).to_bytes(2, "big") + chunk)
                        if not lib.aether_tls13_client_feed(client, part, len(chunk) + 5):
                            return False, None
                    changed = True
                elif fragment and record[0] == 23 and reframer:
                    for part in reframer.split(record):
                        if not lib.aether_tls13_client_feed(client, buf(part), len(part)):
                            return False, None
                else:
                    if not lib.aether_tls13_client_feed(client, buf(record), len(record)):
                        return False, None
            self.assertTrue(lib.aether_tls13_client_finish(client, output, len(output), c.byref(written)))
            finished = output.raw[:written.value]
            client_sock.sendall(finished)
            request = b"GET / HTTP/1.1\r\nHost: localhost.test\r\n\r\n"
            self.assertTrue(lib.aether_tls13_client_write(
                client, buf(request), len(request), output, len(output), c.byref(written)))
            application = output.raw[:written.value]
            client_sock.sendall(application)
            response = recv_record(client_sock)
            decrypted = buf(response)
            self.assertTrue(lib.aether_tls13_client_read(client, decrypted, len(response), c.byref(written)))
            self.assertEqual(decrypted.raw[5:5+written.value], b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nOK")
            result = True
            self.assertEqual(len(verified), 1)
            self.assertEqual(len(signature_evidence), 1)
            return result, {"entropy": entropy, "hello": hello, "records": records,
                            "finished": finished, "application": application, "response": response,
                            "chain_hash": verified[0], "signature_hash": signature_evidence[0],
                            "root": root_der, "utc": utc.to_bytes(8, "big")}
        finally:
            lib.aether_tls13_client_clear(client)
            lib.aether_x509_auth_clear(c.byref(trust))
            client_sock.close()
            thread.join(12)
            self.assertFalse(thread.is_alive(), "TLS peer did not stop")
            if result and server_errors:
                raise server_errors[0]

    def test_authenticated_exchange(self):
        ok, _ = self.exchange(fragment=True)
        self.assertTrue(ok)

    def test_rejects_wrong_hostname(self):
        self.assertFalse(self.exchange(hostname=b"wrong.test")[0])

    def test_rejects_signature(self):
        self.assertFalse(self.exchange(reject_signature=True)[0])

    def test_rejects_tampering(self):
        for mode in ("hello", "cipher"):
            with self.subTest(mode=mode):
                self.assertFalse(self.exchange(tamper=mode)[0])

    def test_post_handshake_and_key_update(self):
        tx, rx = bytes(range(32)), bytes(range(32, 64))
        client = c.create_string_buffer(40000)
        self.assertTrue(lib.test_tls13_connected(client, buf(tx), buf(rx)))
        out, written = c.create_string_buffer(16406), size()

        def nonce(secret, seq):
            iv = expand_label(secret, b"iv", b"", 12)
            return bytes(a ^ b for a, b in zip(iv, seq.to_bytes(12, "big")))

        def seal(secret, seq, kind, data):
            cipher = ChaCha20Poly1305(expand_label(secret, b"key", b"", 32))
            plain = data + bytes([kind])
            header = b"\x17\x03\x03" + (len(plain)+16).to_bytes(2, "big")
            return header + cipher.encrypt(nonce(secret, seq), plain, header)

        def read(record):
            data = buf(record)
            ok = lib.aether_tls13_client_read(client, data, len(record), c.byref(written))
            return ok, data.raw[5:5+written.value] if ok else b""

        try:
            ticket = bytes(8) + b"\x00\x00\x01T\x00\x00"
            message = b"\x04" + len(ticket).to_bytes(3, "big") + ticket
            self.assertEqual(read(seal(rx, 0, 22, message[:3])), (True, b""))
            self.assertEqual(read(seal(rx, 1, 22, message[3:])), (True, b""))
            self.assertEqual(read(seal(rx, 2, 22, b"\x18\x00\x00\x01\x01")), (True, b""))
            self.assertFalse(lib.aether_tls13_client_write(
                client, buf(b"x"), 1, out, len(out), c.byref(written)))
            self.assertTrue(lib.aether_tls13_client_control(client, out, len(out), c.byref(written)))
            control = out.raw[:written.value]
            cipher = ChaCha20Poly1305(expand_label(tx, b"key", b"", 32))
            self.assertEqual(cipher.decrypt(nonce(tx, 0), control[5:], control[:5]),
                             b"\x18\x00\x00\x01\x00\x16")
            rx = expand_label(rx, b"traffic upd", b"", 32)
            tx = expand_label(tx, b"traffic upd", b"", 32)
            self.assertEqual(read(seal(rx, 0, 23, b"hello")), (True, b"hello"))
            self.assertTrue(lib.aether_tls13_client_write(
                client, buf(b"reply"), 5, out, len(out), c.byref(written)))
            record = out.raw[:written.value]
            cipher = ChaCha20Poly1305(expand_label(tx, b"key", b"", 32))
            self.assertEqual(cipher.decrypt(nonce(tx, 0), record[5:], record[:5]), b"reply\x17")
            self.assertEqual(read(seal(rx, 1, 21, b"\x01\x00")), (True, b""))
            self.assertFalse(read(seal(rx, 2, 23, b"late"))[0])
            self.assertTrue(lib.aether_tls13_client_close(client, out, len(out), c.byref(written)))
            record = out.raw[:written.value]
            self.assertEqual(cipher.decrypt(nonce(tx, 1), record[5:], record[:5]), b"\x01\x00\x15")
            self.assertFalse(lib.aether_tls13_client_close(client, out, len(out), c.byref(written)))
        finally:
            lib.aether_tls13_client_clear(client)


if __name__ == "__main__":
    unittest.main()
