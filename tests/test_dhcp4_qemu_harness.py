import runpy
import socket
import struct
import threading
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
HARNESS = runpy.run_path(str(ROOT / "scripts" / "test-virtio-net.py"))


class Dhcp4HarnessTests(unittest.TestCase):
    def test_independent_reply_frame_checksums_and_options(self) -> None:
        client_mac = HARNESS["MAC"]
        peer_mac = bytes.fromhex("020000000001")
        server = bytes((192, 0, 2, 1))
        broadcast = bytes((255, 255, 255, 255))
        reply = HARNESS["dhcp4_reply"](2, b"\x12\x34\x56\x78", client_mac,
                                          bytes((192, 0, 2, 42)), server)
        frame = HARNESS["ipv4_udp_frame"](server, broadcast, peer_mac, client_mac,
                                             67, 68, reply)
        checksum = HARNESS["checksum"]
        self.assertEqual(checksum(frame[14:34]), 0)
        udp_length = struct.unpack_from("!H", frame, 38)[0]
        self.assertEqual(checksum(frame[26:34] + b"\0\x11" +
                                  struct.pack("!H", udp_length) + frame[34:34 + udp_length]), 0)
        self.assertEqual(HARNESS["dhcp4_options"](reply)[53], [b"\x02"])

    def test_frame_reader_filters_dhcp4_both_ways(self) -> None:
        dhcp = bytearray.fromhex("ffffffffffff5254001234560800") + bytearray(28)
        dhcp[14] = 0x45
        dhcp[23] = 17
        dhcp[34:38] = bytes.fromhex("00440043")
        other = bytes.fromhex("52540012345602000000000186dd") + bytes(40)

        def wrapped(frame: bytes | bytearray) -> bytes:
            return struct.pack("!I", len(frame)) + frame

        for include, expected in ((False, other), (True, bytes(dhcp))):
            left, right = socket.socketpair()
            try:
                worker = threading.Thread(target=lambda: right.sendall(wrapped(dhcp) + wrapped(other)))
                worker.start()
                self.assertEqual(HARNESS["frame_read"](left, 1, include_dhcp4=include), expected)
                worker.join(timeout=1)
                self.assertFalse(worker.is_alive())
            finally:
                left.close()
                right.close()

    def test_dhcp_parser_rejects_missing_end(self) -> None:
        message = bytearray(300)
        message[236:240] = bytes((99, 130, 83, 99))
        with self.assertRaises(RuntimeError):
            HARNESS["dhcp4_options"](bytes(message))


if __name__ == "__main__":
    unittest.main()
