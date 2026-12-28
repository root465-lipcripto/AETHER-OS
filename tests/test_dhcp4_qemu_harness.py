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

        left, right = socket.socketpair()
        skipped = []
        try:
            worker = threading.Thread(target=lambda: right.sendall(wrapped(other) + wrapped(dhcp)))
            worker.start()
            self.assertEqual(HARNESS["frame_read"](left, 1, include_dhcp4=True,
                                                    on_skip=skipped.append), bytes(dhcp))
            worker.join(timeout=1)
            self.assertFalse(worker.is_alive())
            self.assertEqual(skipped, [other])
        finally:
            left.close()
            right.close()

    def test_dhcp_parser_rejects_missing_end(self) -> None:
        message = bytearray(300)
        message[236:240] = bytes((99, 130, 83, 99))
        with self.assertRaises(RuntimeError):
            HARNESS["dhcp4_options"](bytes(message))

    def test_ipv4_peer_answers_arp_and_checksummed_udp(self) -> None:
        left, right = socket.socketpair()
        peer_mac = bytes.fromhex("020000000001")
        guest_mac = HARNESS["MAC"]
        server = bytes((192, 0, 2, 1))
        guest = bytes((192, 0, 2, 42))
        try:
            arp = (b"\xff" * 6 + guest_mac + b"\x08\x06" +
                   b"\x00\x01\x08\x00\x06\x04\x00\x01" + guest_mac + guest +
                   bytes(6) + server)
            self.assertFalse(HARNESS["answer_ipv4_udp_peer"](
                left, arp, peer_mac, guest_mac, guest, server))
            reply = HARNESS["frame_read"](right, 1)
            self.assertEqual(reply[:6], guest_mac)
            self.assertEqual(reply[6:12], peer_mac)
            self.assertEqual(reply[20:22], b"\x00\x02")
            self.assertEqual(reply[28:32], server)

            request = HARNESS["ipv4_udp_frame"](guest, server, guest_mac, peer_mac,
                                                 9000, 9001, b"PING")
            self.assertTrue(HARNESS["answer_ipv4_udp_peer"](
                left, request, peer_mac, guest_mac, guest, server))
            pong = HARNESS["frame_read"](right, 1)
            self.assertEqual(struct.unpack_from("!HH", pong, 34), (9001, 9000))
            length = struct.unpack_from("!H", pong, 38)[0]
            self.assertEqual(pong[42:34 + length], b"PONG")
            self.assertEqual(HARNESS["checksum"](pong[14:34]), 0)
            self.assertEqual(HARNESS["checksum"](
                pong[26:34] + b"\0\x11" + struct.pack("!H", length) + pong[34:34 + length]), 0)
        finally:
            left.close()
            right.close()


if __name__ == "__main__":
    unittest.main()
