#!/usr/bin/env python3
"""Replay a host-authenticated OpenSSL TLS exchange in a freestanding AEX."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tests")]
import afs
from qemu_user_session import run
from test_tls13_client import ClientTest


def array(name, data):
    return "static const uint8_t " + name + "[]={" + ",".join(str(x) for x in data) + "};\n"


def main():
    ClientTest.setUpClass()
    try:
        case = ClientTest("test_authenticated_exchange")
        ok, fixture = case.exchange()
        if not ok:
            raise RuntimeError("host TLS exchange failed")
        with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="tls-aex-") as directory:
            work = Path(directory)
            header = "#include <stdint.h>\n#include <stddef.h>\n"
            for name in ("entropy", "hello", "finished", "application", "response"):
                header += array("fixture_" + name, fixture[name])
            root = fixture["root"]
            # Repeated test roots exercise reads across the 64 KiB AFS limit.
            entry = len(root).to_bytes(3, "big") + root
            bundle = b"ATB1\x00\x80\x00\x00" + entry * 128
            if len(bundle) <= 65536:
                raise RuntimeError("test bundle did not cross the AFS read boundary")
            (work / "roots.atb").write_bytes(bundle)
            header += f'#define FIXTURE_BUNDLE_SIZE {len(bundle)}u\n'
            header += array("fixture_plaintext", b"HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nOK")
            for i, record in enumerate(fixture["records"]):
                header += array(f"fixture_record_{i}", record)
            header += "static const struct { const uint8_t *data; size_t size; } fixture_records[]={"
            header += ",".join(f"{{fixture_record_{i},sizeof(fixture_record_{i})}}"
                               for i in range(len(fixture["records"]))) + "};\n"
            (work / "tls_fixture.h").write_text(header)
            shutil.copyfile(ROOT / "tests/aex-tls-client.c", work / "client.c")
            sources = ["sha256", "tls13_keys", "chacha20_poly1305", "tls13_record", "x25519",
                       "tls13_client", "rsa_verify", "x509_verify", "tls_trust_file"]
            subprocess.run([ROOT / "scripts/build-aex-c.sh", work / "client.c", work / "init.aex",
                            "init", *(ROOT / "userspace" / (s + ".c") for s in sources)], check=True)
            afs.format_image(work / "afs.raw", 1024 * 1024)
            afs.put_file(work / "afs.raw", "init.aex", work / "init.aex")
            afs.put_file(work / "afs.raw", "tls-roots.atb", work / "roots.atb")
            for firmware in ("BIOS", "UEFI"):
                for count in (1, 4):
                    run(work, firmware, count, (b"AETHER TLS HANDSHAKE OK",),
                        "authenticated TLS fixture", require_parallel=False)
    finally:
        ClientTest.tearDownClass()


if __name__ == "__main__":
    main()
