#!/usr/bin/env python3
"""Exercise the VirtIO-net driver over QEMU's framed socket backend."""

from __future__ import annotations

import os
import argparse
import ipaddress
import selectors
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAC = bytes.fromhex("525400123456")
QEMU = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")


def checksum(data: bytes) -> int:
    if len(data) & 1:
        data += b"\0"
    total = sum((data[i] << 8) | data[i + 1] for i in range(0, len(data), 2))
    while total >> 16:
        total = (total & 0xffff) + (total >> 16)
    return (~total) & 0xffff


def frame_read(connection: socket.socket, timeout: float) -> bytes:
    connection.settimeout(timeout)
    size = struct.unpack("!I", receive_exact(connection, 4))[0]
    if size < 14 or size > 2048:
        raise RuntimeError(f"invalid QEMU socket frame length: {size}")
    return receive_exact(connection, size)


def receive_exact(connection: socket.socket, size: int) -> bytes:
    chunks = bytearray()
    while len(chunks) < size:
        part = connection.recv(size - len(chunks))
        if not part:
            raise RuntimeError("QEMU network socket closed while reading a frame")
        chunks.extend(part)
    return bytes(chunks)


def frame_write(connection: socket.socket, frame: bytes) -> None:
    connection.sendall(struct.pack("!I", len(frame)) + frame)


def inbound_ipv4_frame(payload: bytes = b"AETHER-RX") -> bytes:
    header = bytearray(20)
    header[0] = 0x45
    struct.pack_into("!H", header, 2, len(header) + len(payload))
    struct.pack_into("!H", header, 4, 1)
    header[8] = 64
    header[9] = 17
    header[12:16] = bytes((192, 0, 2, 1))
    header[16:20] = bytes((198, 51, 100, 2))
    struct.pack_into("!H", header, 10, checksum(bytes(header)))
    ethernet = MAC + bytes.fromhex("020000000001") + b"\x08\x00"
    return ethernet + bytes(header) + payload


def inbound_ipv6_frame() -> bytes:
    payload = b"AETHER6-RX"
    header = bytearray(40)
    header[0] = 0x60
    struct.pack_into("!H", header, 4, 8 + len(payload))
    header[6] = 0
    header[7] = 64
    header[8:24] = ipaddress.IPv6Address("2001:db8::1").packed
    header[24:40] = ipaddress.IPv6Address("2001:db8::2").packed
    # Hop-by-Hop Options containing six Pad1 options, followed by an
    # experimental next header value and its payload.
    return MAC + bytes.fromhex("020000000001") + b"\x86\xdd" + bytes(header) + \
        bytes((253, 0, 0, 0, 0, 0, 0, 0)) + payload


def icmpv6_frame(source: bytes, destination: bytes, source_mac: bytes,
                 destination_mac: bytes, message: bytes, hop_limit: int) -> bytes:
    message = bytearray(message)
    message[2:4] = b"\0\0"
    pseudo = source + destination + struct.pack("!I3xB", len(message), 58)
    struct.pack_into("!H", message, 2, checksum(pseudo + message))
    header = bytearray(40)
    header[0] = 0x60
    struct.pack_into("!H", header, 4, len(message))
    header[6:8] = bytes((58, hop_limit))
    header[8:24], header[24:40] = source, destination
    return destination_mac + source_mac + b"\x86\xdd" + header + message


def check_control_reply(frame: bytes, source: bytes, destination: bytes,
                        destination_mac: bytes, message_type: int, body: bytes,
                        hop_limit: int) -> None:
    if len(frame) < 58 or frame[:6] != destination_mac or frame[6:12] != MAC or \
            frame[12:14] != b"\x86\xdd" or frame[14] >> 4 != 6 or \
            frame[20] != 58 or frame[21] != hop_limit or \
            frame[22:38] != source or frame[38:54] != destination:
        raise RuntimeError(f"invalid IPv6 control response: {frame.hex()}")
    length = struct.unpack_from("!H", frame, 18)[0]
    message = frame[54:54 + length]
    pseudo = source + destination + struct.pack("!I3xB", length, 58)
    if len(message) != length or checksum(pseudo + message) != 0 or \
            message[:2] != bytes((message_type, 0)) or message[4:] != body:
        raise RuntimeError(f"invalid ICMPv6 response: {message.hex()}")


def test_ipv6_control(connection: socket.socket) -> None:
    local = ipaddress.IPv6Address("fe80::5054:ff:fe12:3456").packed
    peer = ipaddress.IPv6Address("fe80::1").packed
    solicited = ipaddress.IPv6Address("ff02::1:ff12:3456").packed
    peer_mac = bytes.fromhex("020000000001")
    multicast_mac = bytes.fromhex("3333ff123456")
    ns = bytes((135, 0, 0, 0, 0, 0, 0, 0)) + local + bytes((1, 1)) + peer_mac
    bad_checksum = bytearray(icmpv6_frame(peer, solicited, peer_mac, multicast_mac, ns, 255))
    bad_checksum[56] ^= 1
    frame_write(connection, bad_checksum)
    frame_write(connection, icmpv6_frame(peer, solicited, peer_mac, multicast_mac, ns, 254))
    bad_option = ns[:25] + b"\0" + ns[26:]
    frame_write(connection, icmpv6_frame(peer, solicited, peer_mac, multicast_mac, bad_option, 255))
    frame_write(connection, icmpv6_frame(peer, solicited, peer_mac, multicast_mac, ns, 255))
    na_body = b"\x60\0\0\0" + local + bytes((2, 1)) + MAC
    check_control_reply(frame_read(connection, 5), local, peer, peer_mac, 136, na_body, 255)

    echo_body = b"\x12\x34\0\x01AETHER ECHO"
    echo = bytes((128, 0, 0, 0)) + echo_body
    frame_write(connection, icmpv6_frame(peer, local, peer_mac, MAC, echo, 64))
    check_control_reply(frame_read(connection, 5), local, peer, peer_mac, 129, echo_body, 64)

    dad = bytes((135, 0, 0, 0, 0, 0, 0, 0)) + local
    frame_write(connection, icmpv6_frame(bytes(16), solicited, peer_mac, multicast_mac, ns, 255))
    frame_write(connection, icmpv6_frame(bytes(16), solicited, peer_mac, multicast_mac, dad, 255))
    all_nodes = ipaddress.IPv6Address("ff02::1").packed
    dad_body = b"\x20\0\0\0" + local + bytes((2, 1)) + MAC
    check_control_reply(frame_read(connection, 5), local, all_nodes,
                        bytes.fromhex("333300000001"), 136, dad_body, 255)


def check_dad_probe(connection: socket.socket, address: str = "fe80::5054:ff:fe12:3456") -> None:
    frame = frame_read(connection, 5)
    local = ipaddress.IPv6Address(address).packed
    destination = ipaddress.IPv6Address("ff02::1:ff12:3456").packed
    if len(frame) < 78 or frame[:6] != bytes.fromhex("3333ff123456") or \
            frame[6:12] != MAC or frame[22:38] != bytes(16) or \
            frame[38:54] != destination or frame[20:22] != bytes((58, 255)) or \
            frame[54:56] != bytes((135, 0)) or frame[62:78] != local:
        raise RuntimeError(f"invalid DAD solicitation: {frame.hex()}")
    pseudo = bytes(16) + destination + struct.pack("!I3xB", 24, 58)
    if checksum(pseudo + frame[54:78]) != 0:
        raise RuntimeError("invalid DAD solicitation checksum")


def test_router_discovery(connection: socket.socket, global_echo: bool = True, dns: bool = False) -> None:
    local = ipaddress.IPv6Address("fe80::5054:ff:fe12:3456").packed
    routers = ipaddress.IPv6Address("ff02::2").packed
    frame = frame_read(connection, 5)
    if len(frame) < 70 or frame[:6] != bytes.fromhex("333300000002") or frame[6:12] != MAC or \
            frame[20:22] != bytes((58, 255)) or frame[22:38] != local or frame[38:54] != routers or \
            frame[54:56] != bytes((133, 0)) or frame[62:70] != bytes((1, 1)) + MAC or \
            checksum(local + routers + struct.pack("!I3xB", 16, 58) + frame[54:70]):
        raise RuntimeError(f"invalid router solicitation: {frame.hex()}")
    peer = ipaddress.IPv6Address("fe80::1").packed
    all_nodes = ipaddress.IPv6Address("ff02::1").packed
    peer_mac = bytes.fromhex("020000000001")
    prefix = ipaddress.IPv6Address("2001:db8:1::").packed
    ra = bytearray(16)
    ra[0], ra[4], ra[5] = 134, 64, 8
    struct.pack_into("!HII", ra, 6, 60, 30000, 1000)
    pio = bytes((3, 4, 64, 0xc0)) + struct.pack("!III", 3600, 1800, 0) + prefix
    rdnss = (bytes((25, 5, 0, 0)) + struct.pack("!I", 120) +
             ipaddress.IPv6Address("2001:db8:1::2").packed +
             ipaddress.IPv6Address("2001:db8:1::1").packed) if dns else b""
    dnssl = b""
    if dns:
        names = b"\x04test\x00" + b"\x3f" + b"a" * 63 + b"\x04test\x00"
        padded = names + bytes((-len(names)) % 8)
        dnssl = bytes((31, (8 + len(padded)) // 8, 0, 0)) + struct.pack("!I", 120) + padded
    ra += bytes((1, 1)) + peer_mac + bytes((5, 1, 0, 0)) + struct.pack("!I", 1500) + rdnss + dnssl + pio
    bad = bytearray(ra); bad[17] = 0
    frame_write(connection, icmpv6_frame(peer, all_nodes, peer_mac, bytes.fromhex("333300000001"), bad, 255))
    frame_write(connection, icmpv6_frame(peer, all_nodes, peer_mac, bytes.fromhex("333300000001"), ra, 254))
    frame_write(connection, icmpv6_frame(peer, all_nodes, peer_mac, bytes.fromhex("333300000001"), ra, 255))
    check_dad_probe(connection, "2001:db8:1:0:5054:ff:fe12:3456")
    second = ipaddress.IPv6Address("2001:db8:2:0:5054:ff:fe12:3456").packed
    second_ra = bytearray(ra)
    second_ra[-16:] = ipaddress.IPv6Address("2001:db8:2::").packed
    frame_write(connection, icmpv6_frame(peer, all_nodes, peer_mac, bytes.fromhex("333300000001"), second_ra, 255))
    check_dad_probe(connection, "2001:db8:2:0:5054:ff:fe12:3456")
    conflict = bytes((136, 0, 0, 0, 0x20, 0, 0, 0)) + second + bytes((2, 1)) + peer_mac
    frame_write(connection, icmpv6_frame(peer, all_nodes, peer_mac, bytes.fromhex("333300000001"), conflict, 255))
    if not global_echo:
        return
    time.sleep(1.2)
    first = ipaddress.IPv6Address("2001:db8:1:0:5054:ff:fe12:3456").packed
    body = b"\x12\x34\0\x01SLAAC"
    frame_write(connection, icmpv6_frame(peer, first, peer_mac, MAC, bytes((128, 0, 0, 0)) + body, 64))
    check_control_reply(frame_read(connection, 5), first, peer, peer_mac, 129, body, 64)


def check_neighbor_probe(connection: socket.socket, number: int) -> None:
    frame = frame_read(connection, 5)
    local = ipaddress.IPv6Address("fe80::5054:ff:fe12:3456").packed
    target = ipaddress.IPv6Address(f"fe80::{number}").packed
    destination = ipaddress.IPv6Address(f"ff02::1:ff00:{number}").packed
    if len(frame) < 86 or frame[:6] != bytes((0x33, 0x33, 0xff, 0, 0, number)) or \
            frame[6:12] != MAC or frame[20:22] != bytes((58, 255)) or \
            frame[22:38] != local or frame[38:54] != destination or \
            frame[54:56] != bytes((135, 0)) or frame[62:78] != target or \
            frame[78:86] != bytes((1, 1)) + MAC:
        raise RuntimeError(f"invalid neighbor solicitation: {frame.hex()}")
    if checksum(local + destination + struct.pack("!I3xB", 32, 58) + frame[54:86]):
        raise RuntimeError("invalid neighbor solicitation checksum")


def test_neighbor_resolution(connection: socket.socket) -> None:
    local = ipaddress.IPv6Address("fe80::5054:ff:fe12:3456").packed
    peer = ipaddress.IPv6Address("fe80::1").packed
    peer_mac = bytes.fromhex("020000000001")
    check_neighbor_probe(connection, 1)
    advertisement = bytes((136, 0, 0, 0, 0x60, 0, 0, 0)) + peer + bytes((2, 1)) + peer_mac
    wrong_mac = bytes.fromhex("020000000099")
    invalid = advertisement[:-6] + wrong_mac
    frame_write(connection, icmpv6_frame(peer, local, wrong_mac, MAC, invalid, 254))
    frame_write(connection, icmpv6_frame(peer, local, peer_mac, MAC, advertisement, 255))

    global_peer = ipaddress.IPv6Address("2001:db8:1::1").packed
    frame = frame_read(connection, 5)
    multicast = ipaddress.IPv6Address("ff02::1:ff00:1").packed
    if len(frame) < 86 or frame[:6] != bytes.fromhex("3333ff000001") or frame[6:12] != MAC or \
            frame[22:38] != local or frame[38:54] != multicast or frame[54:56] != bytes((135, 0)) or \
            frame[62:78] != global_peer or checksum(local + multicast + struct.pack("!I3xB", 32, 58) + frame[54:86]):
        raise RuntimeError(f"invalid global neighbor solicitation: {frame.hex()}")
    global_advertisement = bytes((136, 0, 0, 0, 0x60, 0, 0, 0)) + global_peer + bytes((2, 1)) + peer_mac
    frame_write(connection, icmpv6_frame(global_peer, local, peer_mac, MAC, global_advertisement, 255))
    for _ in range(3):
        check_neighbor_probe(connection, 2)
    frame = frame_read(connection, 45)
    if len(frame) < 86 or frame[:6] != peer_mac or frame[6:12] != MAC or \
            frame[22:38] != local or frame[38:54] != peer or frame[20:22] != bytes((58, 255)) or \
            frame[54:56] != bytes((135, 0)) or frame[62:78] != peer or \
            checksum(local + peer + struct.pack("!I3xB", 32, 58) + frame[54:86]):
        raise RuntimeError(f"invalid unicast reachability probe: {frame.hex()}")
    frame_write(connection, icmpv6_frame(peer, local, peer_mac, MAC, advertisement, 255))


def test_udp_transport(connection: socket.socket, process: subprocess.Popen[bytes],
                       selector: selectors.BaseSelector, serial: bytearray, large: bool = False) -> None:
    local = ipaddress.IPv6Address("2001:db8:1:0:5054:ff:fe12:3456").packed
    link_local = ipaddress.IPv6Address("fe80::5054:ff:fe12:3456").packed
    peer = ipaddress.IPv6Address("2001:db8:1::1").packed
    peer_mac = bytes.fromhex("020000000001")
    solicitation = frame_read(connection, 5)
    if len(solicitation) < 86 or solicitation[54] != 135 or solicitation[62:78] != peer:
        raise RuntimeError("UDP send did not resolve its global next hop")
    advertisement = bytes((136, 0, 0, 0, 0x60, 0, 0, 0)) + peer + bytes((2, 1)) + peer_mac
    frame_write(connection, icmpv6_frame(peer, link_local, peer_mac, MAC, advertisement, 255))
    frame = frame_read(connection, 5)
    payload = bytes(i % 251 for i in range(1232)) if large else b"hello"
    if len(frame) != 62 + len(payload) or frame[:6] != peer_mac or frame[6:12] != MAC or frame[20] != 17 or \
            frame[22:38] != local or frame[38:54] != peer or \
            struct.unpack_from("!HHH", frame, 54) != (40000, 9000, 8 + len(payload)) or frame[62:] != payload or \
            checksum(local + peer + struct.pack("!I3xB", 8 + len(payload), 17) + frame[54:]):
        raise RuntimeError(f"invalid outbound IPv6 UDP datagram of {len(frame)} bytes")
    marker = b"AETHER UDP LARGE SEND PASS" if large else b"AETHER UDP SEND PASS"
    wait_serial(process, selector, serial, marker, 5)
    payload = bytes(i % 251 for i in range(1232)) if large else b"world"
    udp = bytearray(struct.pack("!HHHH", 9000, 40000, 8 + len(payload), 0) + payload)
    value = checksum(peer + local + struct.pack("!I3xB", len(udp), 17) + udp) or 0xffff
    struct.pack_into("!H", udp, 6, value)
    header = bytearray(40)
    header[0], header[6], header[7] = 0x60, 17, 64
    struct.pack_into("!H", header, 4, len(udp))
    header[8:24], header[24:40] = peer, local
    ethernet = MAC + peer_mac + b"\x86\xdd"
    bad = bytearray(udp); bad[6] ^= 1
    frame_write(connection, ethernet + header + bad)
    frame_write(connection, ethernet + header + udp)


def test_dns_transport(connection: socket.socket, process: subprocess.Popen[bytes],
                       selector: selectors.BaseSelector, serial: bytearray) -> None:
    local = ipaddress.IPv6Address("2001:db8:1:0:5054:ff:fe12:3456").packed
    peer = ipaddress.IPv6Address("2001:db8:1::1").packed
    link_local = ipaddress.IPv6Address("fe80::5054:ff:fe12:3456").packed
    peer_mac = bytes.fromhex("020000000001")
    query_tail = bytes.fromhex("01000001000000000000") + b"\x07example\x04test\x00" + struct.pack("!HH", 28, 1)
    query = b""
    local_port = 0
    def receive_query(destination: bytes) -> None:
        nonlocal query, local_port
        solicitation = frame_read(connection, 5)
        if len(solicitation) < 86 or solicitation[54] != 135 or solicitation[62:78] != destination:
            raise RuntimeError("DNS query did not resolve the server")
        advertisement = bytes((136, 0, 0, 0, 0x60, 0, 0, 0)) + destination + bytes((2, 1)) + peer_mac
        frame_write(connection, icmpv6_frame(destination, link_local, peer_mac, MAC, advertisement, 255))
        frame = frame_read(connection, 5)
        if len(frame) != 64 + len(query_tail) or frame[:6] != peer_mac or frame[20] != 17 or \
                frame[22:38] != local or frame[38:54] != destination:
            raise RuntimeError("invalid DNS query frame")
        port, dst, length = struct.unpack_from("!HHH", frame, 54)
        if not 49152 <= port <= 65535 or dst != 53 or length != 10 + len(query_tail) or frame[64:] != query_tail or \
                checksum(local + destination + struct.pack("!I3xB", length, 17) + frame[54:]):
            raise RuntimeError("invalid DNS query datagram")
        if query and (query != frame[62:] or local_port != port):
            raise RuntimeError("DNS failover changed the transaction")
        query, local_port = frame[62:], port
    wait_serial(process, selector, serial, b"AETHER DNS QUERY START", 5)
    # The first advertised DNS server deliberately does not answer.
    receive_query(ipaddress.IPv6Address("2001:db8:1::2").packed)
    receive_query(peer)
    response = bytearray(query)
    struct.pack_into("!H", response, 2, 0x8180)
    struct.pack_into("!H", response, 6, 2)
    alias_offset = len(response) + 12
    alias = b"\x05alias\xc0\x14"
    response += struct.pack("!HHHIH", 0xc00c, 5, 1, 60, len(alias)) + alias
    address = ipaddress.IPv6Address("2001:db8::42").packed
    response += struct.pack("!HHHIH", 0xc000 | alias_offset, 28, 1, 120, 16) + address
    def send_response(data: bytes) -> None:
        udp = bytearray(struct.pack("!HHHH", 53, local_port, 8 + len(data), 0) + data)
        struct.pack_into("!H", udp, 6, checksum(peer + local + struct.pack("!I3xB", len(udp), 17) + udp) or 0xffff)
        header = bytearray(40)
        header[0], header[6], header[7] = 0x60, 17, 64
        struct.pack_into("!H", header, 4, len(udp))
        header[8:24], header[24:40] = peer, local
        frame_write(connection, MAC + peer_mac + b"\x86\xdd" + header + udp)
    wrong = bytearray(response)
    wrong[1] ^= 1
    send_response(wrong)
    # The receive slot must be released before the second datagram arrives.
    time.sleep(0.5)
    send_response(response)
    wait_serial(process, selector, serial, b"AETHER DNS RESOLVE PASS", 5)
    retry = frame_read(connection, 5)
    if len(retry) != 62 + len(query) or retry[20] != 17 or \
            struct.unpack_from("!HHH", retry, 54) != (40000, 53, 8 + len(query)) or \
            retry[62:] != b"\x12\x35" + query[2:] or \
            checksum(local + peer + struct.pack("!I3xB", 8 + len(query), 17) + retry[54:]):
        raise RuntimeError("DNS timeout query did not reuse the released binding")
    # The peer deliberately does not respond to the second query.
    cached_query = frame_read(connection, 5)
    if len(cached_query) != 62 + len(query) or cached_query[:6] != peer_mac or cached_query[20] != 17:
        raise RuntimeError("invalid cached DNS query")
    local_port, dst, length = struct.unpack_from("!HHH", cached_query, 54)
    if not 49152 <= local_port <= 65535 or dst != 53 or length != 8 + len(query) or \
            cached_query[62:][2:] != query[2:] or \
            checksum(local + peer + struct.pack("!I3xB", length, 17) + cached_query[54:]):
        raise RuntimeError("invalid cached DNS datagram")
    cached_response = bytearray(response)
    cached_response[:2] = cached_query[62:64]
    send_response(cached_response)
    # The repeated cached lookup must not require a network response.
    for port, ident, mode in ((40002, 0x4567, "valid"), (40003, 0x4568, "large"),
                              (40004, 0x4569, "mismatch"), (40005, 0x4570, "short")):
        truncated_query = frame_read(connection, 5)
        if len(truncated_query) != 62 + len(query) or truncated_query[20] != 17 or \
                struct.unpack_from("!HHH", truncated_query, 54) != (port, 53, 8 + len(query)) or \
                struct.unpack_from("!H", truncated_query, 62)[0] != ident or truncated_query[64:] != query[2:]:
            raise RuntimeError("invalid DNS fallback UDP query")
        local_port = port
        truncated = bytearray(truncated_query[62:])
        struct.pack_into("!H", truncated, 2, 0x8380)
        send_response(truncated)
        test_dns_tcp_exchange(connection, local, peer, peer_mac, truncated_query[62:], port, mode)


def test_dns_tcp_exchange(connection: socket.socket, local: bytes, peer: bytes,
                          peer_mac: bytes, query: bytes, port: int, mode: str) -> None:
    def receive() -> tuple[int, int, int, bytes]:
        frame = frame_read(connection, 5)
        if len(frame) < 74 or frame[:6] != peer_mac or frame[6:12] != MAC or frame[20] != 6 or \
                frame[22:38] != local or frame[38:54] != peer:
            raise RuntimeError("invalid DNS TCP frame")
        tcp = frame[54:]
        header = (tcp[12] >> 4) * 4
        if header < 20 or header > len(tcp) or checksum(local + peer + struct.pack("!I3xB", len(tcp), 6) + tcp):
            raise RuntimeError("invalid DNS TCP checksum")
        src, dst, seq, ack = struct.unpack_from("!HHII", tcp)
        if (src, dst) != (port, 53):
            raise RuntimeError("invalid DNS TCP ports")
        return seq, ack, tcp[13], tcp[header:]

    def send(seq: int, ack: int, flags: int, data: bytes = b"") -> None:
        tcp = bytearray(struct.pack("!HHIIHHHH", 53, port, seq & 0xffffffff, ack & 0xffffffff,
                                    (5 << 12) | flags, 4096, 0, 0) + data)
        struct.pack_into("!H", tcp, 16, checksum(peer + local + struct.pack("!I3xB", len(tcp), 6) + tcp))
        header = bytearray(40)
        header[0], header[6], header[7] = 0x60, 6, 64
        struct.pack_into("!H", header, 4, len(tcp))
        header[8:24], header[24:40] = peer, local
        frame_write(connection, MAC + peer_mac + b"\x86\xdd" + header + tcp)

    seq, _, flags, data = receive()
    if flags != 2 or data:
        raise RuntimeError("missing DNS TCP SYN")
    client = (seq + 1) & 0xffffffff
    server = 12000
    send(server, client, 0x12)
    server += 1
    for _ in range(8):
        seq, ack, flags, data = receive()
        if data:
            break
    else:
        raise RuntimeError("missing DNS TCP query")
    framed_query = struct.pack("!H", len(query)) + query
    if seq != client or ack != server or data != framed_query:
        raise RuntimeError("invalid length-prefixed DNS TCP query")
    client = (client + len(data)) & 0xffffffff
    response = bytearray(query)
    struct.pack_into("!H", response, 2, 0x8180)
    struct.pack_into("!H", response, 6, 1)
    response += struct.pack("!HHHIH", 0xc00c, 28, 1, 60, 16) + ipaddress.IPv6Address("2001:db8::42").packed
    if mode == "short":
        framed = struct.pack("!H", 11)
    else:
        if mode == "mismatch":
            response[0] ^= 1
        if mode == "large":
            # A valid additional TXT record makes this larger than a UDP packet.
            txt = (bytes((250,)) + b"x" * 250) * 6
            struct.pack_into("!H", response, 10, 1)
            response += struct.pack("!HHHIH", 0xc00c, 16, 1, 60, len(txt)) + txt
        framed = struct.pack("!H", len(response)) + response
    if mode == "valid":
        # Split the prefix, then coalesce its remainder and body.
        send(server, client, 0x18, framed[:1])
        server += 1
        for _ in range(8):
            _, ack, flags, data = receive()
            if ack == server:
                break
        else:
            raise RuntimeError("missing ACK for split DNS length")
        framed = framed[1:]
    while len(framed) > 700:
        send(server, client, 0x18, framed[:700])
        server += 700
        framed = framed[700:]
        for _ in range(8):
            _, ack, _, _ = receive()
            if ack == server:
                break
        else:
            raise RuntimeError("missing ACK for DNS TCP response segment")
    send(server, client, 0x19, framed)
    server += len(framed) + 1
    for _ in range(512):
        seq, ack, flags, data = receive()
        if flags & 1:
            break
    else:
        raise RuntimeError(f"missing DNS TCP FIN in {mode} exchange")
    if seq != client or ack != server or data:
        raise RuntimeError("invalid DNS TCP close")
    send(server, client + 1, 0x10)


def test_tcp_transport(connection: socket.socket, process: subprocess.Popen[bytes],
                       selector: selectors.BaseSelector, serial: bytearray) -> None:
    local = ipaddress.IPv6Address("2001:db8:1:0:5054:ff:fe12:3456").packed
    link_local = ipaddress.IPv6Address("fe80::5054:ff:fe12:3456").packed
    peer = ipaddress.IPv6Address("2001:db8:1::1").packed
    peer_mac = bytes.fromhex("020000000001")
    solicitation = frame_read(connection, 5)
    if len(solicitation) < 86 or solicitation[54] != 135 or solicitation[62:78] != peer:
        raise RuntimeError("TCP did not resolve the next hop")
    advertisement = bytes((136, 0, 0, 0, 0x60, 0, 0, 0)) + peer + bytes((2, 1)) + peer_mac
    frame_write(connection, icmpv6_frame(peer, link_local, peer_mac, MAC, advertisement, 255))

    last_options: dict[int, bytes] = {}
    peer_timestamp = 5000

    def receive() -> tuple[int, int, int, int, int, bytes]:
        nonlocal last_options
        frame = frame_read(connection, 5)
        if len(frame) < 74 or frame[:6] != peer_mac or frame[6:12] != MAC or frame[20] != 6 or \
                frame[22:38] != local or frame[38:54] != peer:
            raise RuntimeError("invalid outbound TCP frame")
        tcp = frame[54:]
        header = (tcp[12] >> 4) * 4
        if header < 20 or header > len(tcp) or checksum(local + peer + struct.pack("!I3xB", len(tcp), 6) + tcp):
            raise RuntimeError("invalid outbound TCP checksum or header")
        last_options = {}
        at = 20
        while at < header:
            kind = tcp[at]
            if kind == 0:
                break
            if kind == 1:
                at += 1
                continue
            if at + 2 > header or tcp[at + 1] < 2 or at + tcp[at + 1] > header or kind in last_options:
                raise RuntimeError("invalid outbound TCP option")
            size = tcp[at + 1]
            last_options[kind] = tcp[at + 2:at + size]
            at += size
        src, dst, seq, ack = struct.unpack_from("!HHII", tcp)
        return src, dst, seq, ack, tcp[13], tcp[header:]

    def send(src: int, dst: int, seq: int, ack: int, flags: int, data: bytes = b"", mss: int = 0,
             sack_permitted: bool = False, sacks: list[tuple[int, int]] | None = None,
             scale: int | None = None, window: int = 4096, timestamp: int | None = None) -> None:
        nonlocal peer_timestamp
        options = struct.pack("!BBH", 2, 4, mss) if mss else b""
        if scale is not None:
            options += bytes((3, 3, scale))
        if sack_permitted:
            options += b"\x04\x02"
        if (src, dst) == (8080, 40000):
            echo = struct.unpack_from("!I", last_options[8])[0] if 8 in last_options else 0
            options += struct.pack("!BBII", 8, 10, peer_timestamp if timestamp is None else timestamp, echo)
            peer_timestamp += 1
        if sacks:
            options += bytes((5, 2 + 8 * len(sacks)))
            options += b"".join(struct.pack("!II", left & 0xffffffff, right & 0xffffffff) for left, right in sacks)
        options += bytes((-len(options)) % 4)
        tcp = bytearray(struct.pack("!HHIIHHHH", src, dst, seq & 0xffffffff, ack & 0xffffffff,
                                    ((20 + len(options)) // 4 << 12) | flags, window, 0, 0) + options + data)
        struct.pack_into("!H", tcp, 16, checksum(peer + local + struct.pack("!I3xB", len(tcp), 6) + tcp))
        header = bytearray(40)
        header[0], header[6], header[7] = 0x60, 6, 64
        struct.pack_into("!H", header, 4, len(tcp))
        header[8:24], header[24:40] = peer, local
        frame_write(connection, MAC + peer_mac + b"\x86\xdd" + header + tcp)

    def until(flags: int = 0, data: bool = False) -> tuple[int, int, int, int, int, bytes]:
        for _ in range(8):
            packet = receive()
            if (not flags or packet[4] & flags == flags) and (not data or packet[5]):
                return packet
        raise RuntimeError("expected TCP segment not received")

    syn = until(2)
    if syn[:2] != (40000, 8080) or syn[3:5] != (0, 2) or syn[5] or 4 not in last_options or \
            last_options.get(3) != b"\x00" or len(last_options.get(8, b"")) != 8:
        raise RuntimeError("invalid TCP SYN")
    peer_seq = 0x12345678
    send(8080, 40000, peer_seq, syn[2] + 1, 0x12, mss=1024, sack_permitted=True, scale=3)
    first = until(data=True)
    if first[:4] != (40000, 8080, (syn[2] + 1) & 0xffffffff, peer_seq + 1) or first[5] != b"hello":
        raise RuntimeError("invalid TCP data")
    # Withhold the ACK and verify retransmission of the same bytes and sequence.
    retry = until(data=True)
    if retry != first:
        raise RuntimeError("TCP retransmission changed the segment")
    # Deliver the tail first. The guest must acknowledge the gap without
    # exposing the tail to the application, then deliver the assembled data.
    send(8080, 40000, peer_seq + 3, syn[2] + 6, 0x18, b"rld")
    for _ in range(16):
        gap_ack = until(0x10)
        if gap_ack[:2] == (40000, 8080) and gap_ack[3] == peer_seq + 1:
            break
    else:
        raise RuntimeError("missing TCP gap acknowledgement")
    if last_options.get(5) != struct.pack("!II", peer_seq + 3, peer_seq + 6):
        raise RuntimeError("missing TCP selective acknowledgement for gap")
    if struct.unpack_from("!I", last_options[8], 4)[0] != 5000:
        raise RuntimeError("out-of-order TCP timestamp replaced the echo")
    send(8080, 40000, peer_seq + 1, syn[2] + 6, 0x18, b"xx", timestamp=4999)
    stale_ack = until(0x10)
    if stale_ack[3] != peer_seq + 1:
        raise RuntimeError("stale TCP timestamp passed PAWS")
    send(8080, 40000, peer_seq + 1, syn[2] + 6, 0x18, b"wo")
    fin = until(1)
    if fin[:4] != (40000, 8080, (syn[2] + 6) & 0xffffffff, peer_seq + 6):
        raise RuntimeError("invalid TCP FIN")
    first_fin_ack = fin[2] + 1
    send(8080, 40000, peer_seq + 6, fin[2] + 1, 0x11)
    final = until(0x10)
    if final[3] != peer_seq + 7:
        raise RuntimeError("invalid TCP final ACK")
    wait_serial(process, selector, serial, b"AETHER TCP LISTEN READY", 5)
    send(8081, 40001, 7000, 0, 2, mss=1024)
    synack = until(0x12)
    if synack[:2] != (40001, 8081) or synack[3] != 7001:
        raise RuntimeError("invalid passive TCP handshake")
    send(8081, 40001, 7001, synack[2] + 1, 0x18, b"ping")
    pong = until(data=True)
    if pong[:4] != (40001, 8081, (synack[2] + 1) & 0xffffffff, 7005) or pong[5] != b"pong":
        raise RuntimeError("invalid passive TCP data")
    send(8081, 40001, 7005, pong[2] + 4, 0x10)
    fin = until(1)
    if fin[2] != (pong[2] + 4) & 0xffffffff or fin[3] != 7005:
        raise RuntimeError("invalid passive connection FIN")
    send(8081, 40001, 7005, fin[2] + 1, 0x11)
    final = until(0x10)
    if final[3] != 7006:
        raise RuntimeError("invalid passive connection final ACK")
    last = None
    for i in range(6):
        port = 40100 + i
        syn = until(2)
        if syn[:2] != (port, 8080):
            raise RuntimeError("invalid repeated TCP open")
        remote = 8000 + i * 100
        client = (syn[2] + 1) & 0xffffffff
        send(8080, port, remote, client, 0x12)
        fin = until(1)
        if fin[:2] != (port, 8080) or fin[2] != client or fin[3] != remote + 1:
            raise RuntimeError("invalid repeated TCP close")
        client = (client + 1) & 0xffffffff
        send(8080, port, remote + 1, client, 0x11)
        for _ in range(16):
            ack = until(0x10)
            if ack[:2] == (port, 8080) and ack[3] == remote + 2:
                break
        else:
            raise RuntimeError("missing repeated TCP final ACK")
        last = port, remote, client
    syn = until(2)
    if syn[:2] != (40200, 8080):
        raise RuntimeError("missing bulk TCP connection")
    base = (syn[2] + 1) & 0xffffffff
    remote = 50000
    send(8080, 40200, remote, base, 0x12, mss=100, sack_permitted=True, scale=4, window=100)
    received = bytearray(1500)
    contiguous = 0
    dropped = None
    duplicate_acks = 0
    repaired = False
    saw_selective_ack = False
    for _ in range(512):
        src, dst, seq, ack, flags, data = receive()
        if (src, dst) != (40200, 8080):
            raise RuntimeError("unexpected bulk TCP ports")
        if flags & 1:
            if contiguous != len(received) or not repaired or seq != (base + len(received)) & 0xffffffff:
                raise RuntimeError("bulk TCP closed before loss recovery")
            send(8080, 40200, remote + 1, seq + 1, 0x11)
            break
        if not data:
            continue
        offset = (seq - base) & 0xffffffff
        if offset + len(data) > len(received) or data != bytes(i % 251 for i in range(offset, offset + len(data))):
            raise RuntimeError("invalid bulk TCP payload")
        if saw_selective_ack and any(received[offset:offset + len(data)]):
            raise RuntimeError("bulk TCP retransmitted selectively acknowledged data")
        if contiguous and dropped is None and offset == contiguous:
            dropped = offset
            continue
        if dropped is not None and offset == dropped and not repaired:
            if duplicate_acks < 3:
                raise RuntimeError("bulk TCP retransmitted before three duplicate ACKs")
            repaired = True
        received[offset:offset + len(data)] = b"\x01" * len(data)
        while contiguous < len(received) and received[contiguous]:
            contiguous += 1
        if dropped is not None and not repaired and offset > dropped:
            duplicate_acks += 1
        blocks = []
        i = contiguous
        while i < len(received) and len(blocks) < 4:
            if not received[i]:
                i += 1
                continue
            left = i
            while i < len(received) and received[i]:
                i += 1
            blocks.append((base + left, base + i))
        if blocks:
            saw_selective_ack = True
        send(8080, 40200, remote + 1, base + contiguous, 0x10, sacks=blocks, window=100)
    else:
        raise RuntimeError("bulk TCP did not finish")
    if not saw_selective_ack:
        raise RuntimeError("bulk TCP did not exercise selective acknowledgements")
    final = until(0x10)
    if final[:2] != (40200, 8080) or final[3] != remote + 2:
        raise RuntimeError("invalid bulk TCP final ACK")
    wait_serial(process, selector, serial, b"AETHER TCP TIMEWAIT READY", 5)
    duplicate_ts = peer_timestamp
    send(8080, 40000, peer_seq + 6, first_fin_ack, 0x11)
    timestamp_ack = until(0x10)
    if timestamp_ack[:2] != (40000, 8080) or timestamp_ack[3] != peer_seq + 7 or \
            struct.unpack_from("!I", last_options.get(8, bytes(8)), 4)[0] != duplicate_ts:
        raise RuntimeError("TIME-WAIT did not echo the duplicate FIN timestamp")
    assert last is not None
    port, remote, client = last
    send(8080, port, remote + 1, client, 0x11)
    ack = until(0x10)
    if ack[:2] != (port, 8080) or ack[2] != client or ack[3] != remote + 2:
        raise RuntimeError("TIME-WAIT did not acknowledge duplicate FIN")


def test_http_transport(connection: socket.socket, process: subprocess.Popen[bytes],
                        selector: selectors.BaseSelector, serial: bytearray) -> None:
    local = ipaddress.IPv6Address("2001:db8:1:0:5054:ff:fe12:3456").packed
    peer = ipaddress.IPv6Address("2001:db8:1::1").packed
    link_local = ipaddress.IPv6Address("fe80::5054:ff:fe12:3456").packed
    peer_mac = bytes.fromhex("020000000001")
    solicitation = frame_read(connection, 5)
    if len(solicitation) < 86 or solicitation[54] != 135 or solicitation[62:78] != peer:
        raise RuntimeError("HTTP did not resolve its next hop")
    advertisement = bytes((136, 0, 0, 0, 0x60, 0, 0, 0)) + peer + bytes((2, 1)) + peer_mac
    frame_write(connection, icmpv6_frame(peer, link_local, peer_mac, MAC, advertisement, 255))

    def receive() -> tuple[int, int, int, int, bytes]:
        frame = frame_read(connection, 5)
        if len(frame) < 74 or frame[:6] != peer_mac or frame[6:12] != MAC or frame[20] != 6 or \
                frame[22:38] != local or frame[38:54] != peer:
            raise RuntimeError("invalid HTTP TCP frame")
        tcp = frame[54:]
        size = (tcp[12] >> 4) * 4
        if size < 20 or size > len(tcp) or checksum(local + peer + struct.pack("!I3xB", len(tcp), 6) + tcp):
            raise RuntimeError("invalid HTTP TCP checksum")
        src, dst, seq = struct.unpack_from("!HHI", tcp)
        if dst != 8080:
            raise RuntimeError("invalid HTTP TCP destination")
        return src, seq, tcp[13], size, tcp[size:]

    def send(port: int, seq: int, ack: int, flags: int, data: bytes = b"") -> None:
        tcp = bytearray(struct.pack("!HHIIHHHH", 8080, port, seq & 0xffffffff, ack & 0xffffffff,
                                    0x5000 | flags, 4096, 0, 0) + data)
        struct.pack_into("!H", tcp, 16, checksum(peer + local + struct.pack("!I3xB", len(tcp), 6) + tcp))
        header = bytearray(40)
        header[0], header[6], header[7] = 0x60, 6, 64
        struct.pack_into("!H", header, 4, len(tcp))
        header[8:24], header[24:40] = peer, local
        frame_write(connection, MAC + peer_mac + b"\x86\xdd" + header + tcp)

    cases = [
        (b"/hello?q=1", b"HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\n"
         b"Transfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n6\r\n world\r\n0\r\nX-Test: yes\r\n\r\n", True),
        (b"/fixed", b"HTTP/1.1 201 Created\r\nContent-Length: 4\r\n\r\ndone", True),
        (b"/invalid", b"HTTP/1.1 200 OK\r\nContent-Length: 1\r\nTransfer-Encoding: chunked\r\n\r\n", False),
        (b"/large", b"HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabc", False),
        (b"/timeout", None, False),
        (b"/after", b"HTTP/1.1 201 Created\r\nContent-Length: 4\r\n\r\ndone", True),
        (b"/close", b"HTTP/1.0 200 OK\r\n\r\nclose", True),
    ]
    for index, (target, response, graceful) in enumerate(cases):
        port, remote = 40300 + index, 90000 + index * 1000
        for _ in range(32):
            src, seq, flags, _, data = receive()
            if src == port and flags & 2:
                break
        else:
            raise RuntimeError("missing HTTP SYN")
        client = (seq + 1) & 0xffffffff
        send(port, remote, client, 0x12)
        request = bytearray()
        for _ in range(64):
            src, seq, flags, _, data = receive()
            if src != port or not data:
                continue
            offset = (seq - client) & 0xffffffff
            if offset > len(request):
                raise RuntimeError("out-of-order HTTP request")
            overlap = min(len(data), len(request) - offset)
            request.extend(data[overlap:])
            send(port, remote + 1, client + len(request), 0x10)
            if request.endswith(b"\r\n\r\n"):
                break
        else:
            raise RuntimeError("incomplete HTTP request")
        expected = b"GET " + target + b" HTTP/1.1\r\nHost: example.test:8080\r\nConnection: close\r\nAccept: */*\r\n\r\n"
        if request != expected:
            raise RuntimeError(f"unexpected HTTP request {request!r}")
        if response is None:
            continue
        # Deliver the tail first to exercise TCP reassembly and incremental parsing.
        split = len(response) // 2
        send(port, remote + 1 + split, client + len(request), 0x18, response[split:])
        send(port, remote + 1, client + len(request), 0x18, response[:split])
        if target == b"/close":
            send(port, remote + 1 + len(response), client + len(request), 0x11)
        if graceful:
            for _ in range(64):
                src, seq, flags, _, data = receive()
                if src == port and flags & 1:
                    if target == b"/close":
                        send(port, remote + 2 + len(response), seq + 1, 0x10)
                    else:
                        send(port, remote + 1 + len(response), seq + 1, 0x11)
                    break
            else:
                raise RuntimeError("missing HTTP close")
    wait_serial(process, selector, serial, b"AETHER HTTP CLIENT PASS", 10)


def wait_serial(process: subprocess.Popen[bytes], selector: selectors.BaseSelector,
                serial: bytearray, marker: bytes, timeout: float) -> None:
    deadline = time.monotonic() + timeout
    while marker not in serial:
        if process.poll() is not None:
            raise RuntimeError(f"QEMU exited {process.returncode}; serial:\n"
                               f"{serial.decode(errors='replace')}")
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise RuntimeError(f"timed out waiting for {marker.decode()}; serial:\n"
                               f"{serial.decode(errors='replace')}")
        if selector.select(min(remaining, 0.2)):
            assert process.stdout is not None
            chunk = os.read(process.stdout.fileno(), 4096)
            if chunk:
                serial.extend(chunk)
                for failure in (b"AETHER VIRTIO NET INIT FAILED",
                                b"AETHER VIRTIO NET RX/TX TEST FAILED",
                                b"KERNEL PANIC"):
                    if failure in serial:
                        raise RuntimeError(f"kernel failure marker {failure.decode()};\n"
                                           f"serial:\n{serial.decode(errors='replace')}")


def run_guest(firmware: str, neighbors: bool = False, udp: bool = False, large: bool = False, dns: bool = False, tcp: bool = False, random_test: bool = False, http: bool = False) -> None:
    (ROOT / "build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="virtio-net-", dir=ROOT / "build") as directory:
        run_guest_in_directory(firmware, Path(directory), neighbors, udp, large, dns, tcp, random_test, http)


def run_guest_in_directory(firmware: str, directory: Path, neighbors: bool = False, udp: bool = False, large: bool = False, dns: bool = False, tcp: bool = False, random_test: bool = False, http: bool = False) -> None:
    env = {**os.environ, "AETHER_TEST_VIRTIO_NET": "1"}
    image = ROOT / "build" / "AETHER.img"
    afs_image = directory / "network.afs"
    init_aex = directory / "init.aex"
    subprocess.run([str(ROOT / "scripts" / "build-aex-c.sh"),
                    str(ROOT / "userspace/netprobe_client.c"),
                    str(directory / "netprobe.aex"), "netprobe"], cwd=ROOT, check=True)
    subprocess.run([str(ROOT / "scripts" / "build-aex-c.sh"),
                    str(ROOT / "userspace/net-deny-test.c"),
                    str(directory / "net-deny.aex"), "net-deny"], cwd=ROOT, check=True)
    subprocess.run([str(ROOT / "scripts/build-network-service.sh"),
                    str(directory / "ipv6-control.aex")], cwd=ROOT, check=True)
    if neighbors or udp or random_test:
        for source, name in (("neighbor_init.c", "init.aex"),
                             ("random_client.c" if random_test else "http_client.c" if http else "tcp_client.c" if tcp else "dns_client.c" if dns else "udp_large_client.c" if large else "udp_client.c" if udp else "neighbor_client.c", "neighbor-test.aex")):
            libraries = []
            if source in ("dns_client.c", "random_client.c"):
                libraries += ["dns.c", "dns_udp.c", "dns_tcp.c"]
            if source == "dns_client.c":
                libraries += ["dns_cache.c", "dns_cache_udp.c"]
            if source == "http_client.c":
                libraries += ["http.c", "http_tcp.c"]
            subprocess.run([str(ROOT / "scripts/build-aex-c.sh"), str(ROOT / "tests" / source),
                            str(directory / name), name] + [str(ROOT / "userspace" / lib) for lib in libraries],
                           cwd=ROOT, check=True)
    else:
        subprocess.run(["as", "--64", "-o", str(directory / "init.o"),
                    str(ROOT / "examples/init.S")], cwd=ROOT, check=True)
        subprocess.run(["objcopy", "-O", "binary", "--only-section=.text",
                    str(directory / "init.o"), str(directory / "init.bin")], cwd=ROOT, check=True)
        subprocess.run(["objcopy", "-O", "binary", "--only-section=.data",
                    str(directory / "init.o"), str(directory / "init.data")], cwd=ROOT, check=True)
        subprocess.run(["python3", str(ROOT / "tools/aex.py"), "pack", str(init_aex),
                    "--code", str(directory / "init.bin"), "--data",
                    str(directory / "init.data"), "--bss-size", "0",
                    "--stack-pages", "2"], cwd=ROOT, check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["python3", str(ROOT / "tools/afs.py"), "format", str(afs_image),
                    "--size-mib", "1"], cwd=ROOT, check=True)
    for name, app in (("init.aex", init_aex), ("netprobe.aex", directory / "netprobe.aex"),
                      ("net-deny.aex", directory / "net-deny.aex"),
                      ("ipv6-control.aex", directory / "ipv6-control.aex")):
        subprocess.run(["python3", str(ROOT / "tools/afs.py"), "put", str(afs_image),
                        name, str(app)], cwd=ROOT, check=True)
    if neighbors or udp or random_test:
        subprocess.run(["python3", str(ROOT / "tools/afs.py"), "put", str(afs_image),
                        "neighbor", str(directory / "ipv6-control.aex")], cwd=ROOT, check=True)
        subprocess.run(["python3", str(ROOT / "tools/afs.py"), "put", str(afs_image),
                        "neighbor-test", str(directory / "neighbor-test.aex")], cwd=ROOT, check=True)
    if firmware == "uefi":
        subprocess.run([str(ROOT / "scripts" / "build-uefi.sh")], cwd=ROOT,
                       env=env, check=True)
        image = ROOT / "build" / "AETHER-UEFI.img"
    else:
        subprocess.run([str(ROOT / "scripts" / "build.sh")], cwd=ROOT,
                       env=env, check=True)
    listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    listener.bind(("127.0.0.1", 0))
    listener.listen(1)
    port = listener.getsockname()[1]
    command = [QEMU, "-machine", "q35" if firmware == "uefi" else "pc",
        "-cpu", os.environ.get("AETHER_QEMU_CPU", "EPYC-v4" if tcp or dns or random_test or http else "qemu64"), "-m", "256M"]
    if firmware == "uefi":
        code = Path(os.environ.get("AETHER_OVMF_CODE", "/usr/share/edk2/ovmf/OVMF_CODE.fd"))
        vars_source = Path(os.environ.get("AETHER_OVMF_VARS", "/usr/share/edk2/ovmf/OVMF_VARS.fd"))
        if not code.is_file() or not vars_source.is_file():
            raise RuntimeError("UEFI mode requires AETHER_OVMF_CODE and AETHER_OVMF_VARS")
        vars_copy = ROOT / "build" / "OVMF_VARS.virtio-net.fd"
        shutil.copyfile(vars_source, vars_copy)
        command += ["-drive", f"if=pflash,unit=0,format=raw,readonly=on,file={code}",
                    "-drive", f"if=pflash,unit=1,format=raw,file={vars_copy}"]
    command += [
        "-drive", f"format=raw,file={image},if=ide",
        "-drive", f"if=none,id=afs0,format=raw,file={afs_image}",
        "-device", "virtio-blk-pci,drive=afs0,disable-modern=on",
        "-netdev", f"socket,id=net0,connect=127.0.0.1:{port}",
        "-device", f"virtio-net-pci,netdev=net0,{os.environ.get('AETHER_VIRTIO_NET_OPTION', 'disable-modern=on')},mac={MAC.hex(':')}",
        "-display", "none", "-serial", "stdio", "-monitor", "none",
        "-no-reboot", "-no-shutdown",
    ]
    process = subprocess.Popen(command, cwd=ROOT, stdin=subprocess.PIPE,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    assert process.stdout is not None and process.stdin is not None
    selector = selectors.DefaultSelector()
    selector.register(process.stdout, selectors.EVENT_READ)
    serial = bytearray()
    connection: socket.socket | None = None
    try:
        listener.settimeout(8)
        try:
            connection, _ = listener.accept()
        except TimeoutError as error:
            raise RuntimeError("QEMU did not connect to VirtIO-net socket backend") from error
        connection.settimeout(8)
        wait_serial(process, selector, serial, b"AETHER VIRTIO NET RX READY", 8)
        outgoing = frame_read(connection, 8)
        if outgoing[:6] != b"\xff" * 6 or outgoing[6:12] != MAC or \
                outgoing[12:14] != b"\x88\xb5" or b"AETHER-TX" not in outgoing:
            raise RuntimeError(f"unexpected guest Ethernet transmit frame: {outgoing.hex()}")
        frame_write(connection, inbound_ipv4_frame())
        frame_write(connection, inbound_ipv6_frame())
        wait_serial(process, selector, serial,
                    b"VirtIO network RX/TX integration test: PASS", 8)
        if random_test:
            check_dad_probe(connection)
            wait_serial(process, selector, serial, b"AETHER RANDOM CLIENT PASS", 10)
            print(f"Random syscall and TCP entropy policy passed under QEMU {firmware.upper()}")
            return
        if udp:
            check_dad_probe(connection)
            wait_serial(process, selector, serial, b"AETHER IPV6 CONTROL READY", 8)
            test_router_discovery(connection, global_echo=False, dns=dns)
            if http:
                test_http_transport(connection, process, selector, serial)
                print(f"IPv6 HTTP GET, chunked and fixed responses, and rejection passed under QEMU {firmware.upper()}")
                return
            if tcp:
                test_tcp_transport(connection, process, selector, serial)
                wait_serial(process, selector, serial, b"AETHER TCP CLIENT PASS", 10)
                print(f"IPv6 TCP active/passive connections, retransmission and close passed under QEMU {firmware.upper()}")
                return
            if dns:
                test_dns_transport(connection, process, selector, serial)
                wait_serial(process, selector, serial, b"AETHER DNS CLIENT PASS", 10)
                print(f"IPv6 DNS discovery, search, failover and AAAA resolution passed under QEMU {firmware.upper()}")
                return
            test_udp_transport(connection, process, selector, serial, large)
            wait_serial(process, selector, serial, b"AETHER UDP LARGE CLIENT PASS" if large else b"AETHER UDP CLIENT PASS", 10)
            print(f"IPv6 UDP bind, route, send, receive and checksum rejection passed under QEMU {firmware.upper()}")
            return
        if neighbors:
            check_dad_probe(connection)
            wait_serial(process, selector, serial, b"AETHER IPV6 CONTROL READY", 8)
            test_router_discovery(connection, global_echo=False)
            test_neighbor_resolution(connection)
            wait_serial(process, selector, serial, b"AETHER NEIGHBOR CLIENT PASS", 15)
            print(f"IPv6 neighbor resolution, cache and timeout passed under QEMU {firmware.upper()}")
            return
        wait_serial(process, selector, serial, b"aether> ", 10)
        serial.clear()
        process.stdin.write(b"start net-deny.aex\n")
        process.stdin.flush()
        wait_serial(process, selector, serial,
                    b"AETHER NET CAPABILITY DENIAL PASS", 5)
        wait_serial(process, selector, serial, b"aether> ", 5)
        serial.clear()
        process.stdin.write(b"reap\n")
        process.stdin.flush()
        wait_serial(process, selector, serial, b"aether> ", 5)
        serial.clear()
        process.stdin.write(b"start-read net-deny.aex\n")
        process.stdin.flush()
        wait_serial(process, selector, serial, b"AETHER NET CAPABILITY DENIAL PASS", 5)
        serial.clear()
        process.stdin.write(b"wait 1\n")
        process.stdin.flush()
        wait_serial(process, selector, serial, b"selected child exited successfully", 5)
        wait_serial(process, selector, serial, b"aether> ", 5)
        serial.clear()
        process.stdin.write(b"start-net netprobe.aex\n")
        process.stdin.flush()
        wait_serial(process, selector, serial, b"AETHER NET USER TX PASS", 5)
        outgoing = frame_read(connection, 5)
        if outgoing[:6] != b"\xff" * 6 or outgoing[6:12] != MAC or \
                outgoing[12:14] != b"\x88\xb5" or b"AETHER-USER-TX" not in outgoing:
            raise RuntimeError(f"unexpected Ring-3 Ethernet frame: {outgoing.hex()}")
        if b"AETHER NET USER ABI PASS" not in serial:
            raise RuntimeError("Ring-3 network ABI validation did not run")
        frame_write(connection, inbound_ipv4_frame(b"AETHER-USER-RX"))
        wait_serial(process, selector, serial,
                    b"AETHER NET USER RX PASS", 8)
        serial.clear()
        process.stdin.write(b"wait 1\n")
        process.stdin.flush()
        wait_serial(process, selector, serial, b"selected child exited successfully", 5)
        wait_serial(process, selector, serial, b"aether> ", 5)
        serial.clear()
        process.stdin.write(b"start-net ipv6-control.aex\n")
        process.stdin.flush()
        check_dad_probe(connection)
        local = ipaddress.IPv6Address("fe80::5054:ff:fe12:3456").packed
        peer = ipaddress.IPv6Address("fe80::1").packed
        all_nodes = ipaddress.IPv6Address("ff02::1").packed
        advertisement = bytes((136, 0, 0, 0, 0x20, 0, 0, 0)) + local
        frame_write(connection, icmpv6_frame(peer, all_nodes, bytes.fromhex("020000000001"),
                                             bytes.fromhex("333300000001"), advertisement, 255))
        wait_serial(process, selector, serial, b"AETHER IPV6 DAD DUPLICATE", 5)
        serial.clear()
        process.stdin.write(b"start-net ipv6-control.aex\n")
        process.stdin.flush()
        check_dad_probe(connection)
        wait_serial(process, selector, serial, b"AETHER IPV6 CONTROL READY", 5)
        test_router_discovery(connection)
        test_ipv6_control(connection)
        print(f"VirtIO-net kernel and Ring-3 TX/RX, IPv6 control replies and rejection passed under QEMU {firmware.upper()}")
    except (OSError, RuntimeError) as error:
        for key, _ in selector.select(0):
            serial.extend(os.read(key.fd, 65536))
        raise RuntimeError(f"{error}; guest serial:\n{serial.decode(errors='replace')}") from error
    finally:
        if connection is not None:
            connection.close()
        listener.close()
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        selector.close()


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--firmware", choices=("bios", "uefi", "both"), default="bios")
    parser.add_argument("--interface", choices=("legacy", "transitional", "modern"), default="legacy")
    parser.add_argument("--neighbors", action="store_true")
    parser.add_argument("--udp", action="store_true")
    parser.add_argument("--udp-large", action="store_true")
    parser.add_argument("--dns", action="store_true")
    parser.add_argument("--tcp", action="store_true")
    parser.add_argument("--http", action="store_true")
    parser.add_argument("--random", action="store_true")
    args = parser.parse_args()
    os.environ["AETHER_VIRTIO_NET_OPTION"] = {
        "legacy": "disable-modern=on", "transitional": "disable-legacy=off",
        "modern": "disable-legacy=on",
    }[args.interface]
    firmware_modes = ("bios", "uefi") if args.firmware == "both" else (args.firmware,)
    for firmware in firmware_modes:
        run_guest(firmware, args.neighbors, args.udp or args.udp_large or args.dns or args.tcp or args.http, args.udp_large, args.dns, args.tcp, args.random, args.http)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"VirtIO-net QEMU test failed: {error}", file=sys.stderr)
        raise SystemExit(1)
