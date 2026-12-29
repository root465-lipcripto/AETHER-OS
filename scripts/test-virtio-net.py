#!/usr/bin/env python3
"""Exercise the VirtIO-net driver over QEMU's framed socket backend."""

from __future__ import annotations

import os
import argparse
import hashlib
import hmac
import ipaddress
import json
import selectors
import select
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time
import traceback
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
MAC = bytes.fromhex("525400123456")
IID_SECRET = bytes(range(1, 33))


def stable_address(prefix: str, counter: int = 0) -> bytes:
    raw = ipaddress.IPv6Address(prefix).packed
    material = (b"AETHER RFC7217 IID v1\0" + raw[:8] + struct.pack("!H", len(MAC)) + MAC +
                struct.pack("!H", 0) + struct.pack("!I", counter))
    iid = hmac.new(IID_SECRET, material, hashlib.sha256).digest()[-8:]
    return raw[:8] + iid
QEMU = os.environ.get("AETHER_QEMU", "qemu-system-x86_64")


def checksum(data: bytes) -> int:
    if len(data) & 1:
        data += b"\0"
    total = sum((data[i] << 8) | data[i + 1] for i in range(0, len(data), 2))
    while total >> 16:
        total = (total & 0xffff) + (total >> 16)
    return (~total) & 0xffff


def frame_read(connection: socket.socket, timeout: float, *, include_dhcp4: bool = False,
               on_skip=None) -> bytes:
    deadline = time.monotonic() + timeout
    while True:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise TimeoutError("timed out waiting for a QEMU Ethernet frame")
        connection.settimeout(remaining)
        size = struct.unpack("!I", receive_exact(connection, 4))[0]
        if size < 14 or size > 2048:
            raise RuntimeError(f"invalid QEMU socket frame length: {size}")
        frame = receive_exact(connection, size)
        ipv4_dhcp = len(frame) >= 42 and frame[12:14] == b"\x08\x00" and \
            frame[14] >> 4 == 4 and frame[23] == 17 and frame[34:38] == b"\x00\x44\x00\x43"
        if (ipv4_dhcp if include_dhcp4 else not ipv4_dhcp):
            return frame
        if on_skip is not None:
            on_skip(frame)


def receive_exact(connection: socket.socket, size: int) -> bytes:
    chunks = bytearray()
    while len(chunks) < size:
        try:
            part = connection.recv(size - len(chunks))
        except TimeoutError as error:
            raise TimeoutError(
                f"QEMU socket frame timed out after {len(chunks)} of {size} bytes"
            ) from error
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


def udp6_frame(source: bytes, destination: bytes, source_mac: bytes,
               destination_mac: bytes, source_port: int, destination_port: int,
               payload: bytes, hop_limit: int = 1) -> bytes:
    datagram = bytearray(struct.pack("!HHHH", source_port, destination_port, 8 + len(payload), 0) + payload)
    value = checksum(source + destination + struct.pack("!I3xB", len(datagram), 17) + datagram) or 0xffff
    struct.pack_into("!H", datagram, 6, value)
    header = bytearray(40)
    header[0], header[6], header[7] = 0x60, 17, hop_limit
    struct.pack_into("!H", header, 4, len(datagram))
    header[8:24], header[24:40] = source, destination
    return destination_mac + source_mac + b"\x86\xdd" + header + datagram


def ipv4_udp_frame(source: bytes, destination: bytes, source_mac: bytes,
                   destination_mac: bytes, source_port: int, destination_port: int,
                   payload: bytes) -> bytes:
    datagram = bytearray(struct.pack("!HHHH", source_port, destination_port, 8 + len(payload), 0) + payload)
    pseudo = source + destination + b"\0\x11" + struct.pack("!H", len(datagram))
    value = checksum(pseudo + datagram) or 0xffff
    struct.pack_into("!H", datagram, 6, value)
    header = bytearray(20)
    header[0], header[8], header[9] = 0x45, 64, 17
    struct.pack_into("!HHH", header, 2, 20 + len(datagram), 1, 0x4000)
    header[12:16], header[16:20] = source, destination
    struct.pack_into("!H", header, 10, checksum(bytes(header)))
    return destination_mac + source_mac + b"\x08\x00" + header + datagram


def dhcp4_options(message: bytes) -> dict[int, list[bytes]]:
    if len(message) < 240 or message[236:240] != bytes((99, 130, 83, 99)):
        raise RuntimeError("invalid DHCPv4 BOOTP cookie or fixed header")
    options: dict[int, list[bytes]] = {}
    offset = 240
    while offset < len(message):
        code = message[offset]
        offset += 1
        if code == 0:
            continue
        if code == 255:
            return options
        if offset >= len(message):
            raise RuntimeError("truncated DHCPv4 option length")
        size = message[offset]
        offset += 1
        if size > len(message) - offset:
            raise RuntimeError("truncated DHCPv4 option value")
        options.setdefault(code, []).append(message[offset:offset + size])
        offset += size
    raise RuntimeError("DHCPv4 message omitted end option")


def dhcp4_reply(message_type: int, xid: bytes, client_mac: bytes, address: bytes,
                server: bytes, lease: int = 12, renew: int = 3, rebind: int = 8) -> bytes:
    message = bytearray(300)
    message[0:3] = bytes((2, 1, 6))
    message[4:8] = xid
    message[16:20] = address
    message[28:34] = client_mac
    message[236:240] = bytes((99, 130, 83, 99))
    option_bytes = bytearray()
    values = ((53, bytes((message_type,))), (54, server),
              (1, bytes((255, 255, 255, 0))), (3, server),
              (6, bytes((192, 0, 2, 53))),
              (51, struct.pack("!I", lease)), (58, struct.pack("!I", renew)),
              (59, struct.pack("!I", rebind)))
    for code, value in values:
        option_bytes.extend((code, len(value)))
        option_bytes.extend(value)
    option_bytes.append(255)
    message[240:240 + len(option_bytes)] = option_bytes
    return bytes(message)


def ipv6_fragment_frame(source: bytes, destination: bytes, source_mac: bytes,
                        destination_mac: bytes, next_header: int, data: bytes,
                        identification: int, offset: int, more: bool,
                        hop_limit: int = 64) -> bytes:
    if offset % 8 or offset < 0 or offset > 65528 or len(data) > 65535:
        raise ValueError("invalid IPv6 fragment bounds")
    header = bytearray(40)
    header[0], header[6], header[7] = 0x60, 44, hop_limit
    struct.pack_into("!H", header, 4, 8 + len(data))
    header[8:24], header[24:40] = source, destination
    fragment = bytearray(8)
    fragment[0] = next_header
    struct.pack_into("!H", fragment, 2, offset | int(more))
    struct.pack_into("!I", fragment, 4, identification)
    return destination_mac + source_mac + b"\x86\xdd" + header + fragment + data


def dhcp_options(message: bytes) -> dict[int, list[bytes]]:
    options: dict[int, list[bytes]] = {}
    offset = 4
    while offset < len(message):
        if len(message) - offset < 4:
            raise RuntimeError("truncated DHCPv6 option header")
        code, size = struct.unpack_from("!HH", message, offset)
        offset += 4
        if size > len(message) - offset:
            raise RuntimeError("truncated DHCPv6 option body")
        options.setdefault(code, []).append(message[offset:offset + size])
        offset += size
    return options


def dhcp_option(code: int, value: bytes) -> bytes:
    return struct.pack("!HH", code, len(value)) + value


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


def test_ipv6_control(connection: socket.socket, local: bytes | None = None) -> None:
    local = local if local is not None else stable_address("fe80::")
    peer = ipaddress.IPv6Address("fe80::1").packed
    solicited = ipaddress.IPv6Address("ff02::1:ff00:0").packed[:13] + local[-3:]
    peer_mac = bytes.fromhex("020000000001")
    multicast_mac = bytes.fromhex("3333ff") + local[-3:]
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


def check_dad_probe(connection: socket.socket, address: str | bytes | None = None,
                    skip_router_solicitations: bool = False) -> bytes:
    local = stable_address("fe80::") if address is None else (
        address if isinstance(address, bytes) else ipaddress.IPv6Address(address).packed)
    try:
        for _ in range(8 if skip_router_solicitations else 1):
            frame = frame_read(connection, 5)
            if not skip_router_solicitations or frame[54:56] != bytes((133, 0)):
                break
        else:
            raise TimeoutError("only router solicitations arrived")
    except TimeoutError as error:
        raise RuntimeError(f"timed out waiting for DAD probe for {ipaddress.IPv6Address(local)}") from error
    suffix = local[-3:]
    destination_bytes = bytearray(16)
    destination_bytes[0:2] = b"\xff\x02"
    destination_bytes[11] = 1
    destination_bytes[12] = 0xff
    destination_bytes[13:16] = suffix
    destination = bytes(destination_bytes)
    multicast_mac = bytes((0x33, 0x33, 0xff)) + suffix
    if len(frame) < 78 or frame[:6] != multicast_mac or \
            frame[6:12] != MAC or frame[22:38] != bytes(16) or \
            frame[38:54] != destination or frame[20:22] != bytes((58, 255)) or \
            frame[54:56] != bytes((135, 0)) or frame[62:78] != local:
        raise RuntimeError(f"invalid DAD solicitation: {frame.hex()}")
    pseudo = bytes(16) + destination + struct.pack("!I3xB", 24, 58)
    if checksum(pseudo + frame[54:78]) != 0:
        raise RuntimeError("invalid DAD solicitation checksum")
    return local


def test_router_discovery(connection: socket.socket, global_echo: bool = True, dns: bool = False,
                          local: bytes | None = None, mtu: int = 1500) -> None:
    local = local if local is not None else stable_address("fe80::")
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
    # Deliberately differ from the fixed defaults so neighbor QEMU coverage
    # exercises RA timer propagation into the cache and resolution service.
    struct.pack_into("!HII", ra, 6, 60, 200, 250)
    pio = bytes((3, 4, 64, 0xc0)) + struct.pack("!III", 3600, 1800, 0) + prefix
    rdnss = (bytes((25, 5, 0, 0)) + struct.pack("!I", 120) +
             ipaddress.IPv6Address("2001:db8:1::2").packed +
             ipaddress.IPv6Address("2001:db8:1::1").packed) if dns else b""
    dnssl = b""
    if dns:
        names = b"\x04test\x00" + b"\x3f" + b"a" * 63 + b"\x04test\x00"
        padded = names + bytes((-len(names)) % 8)
        dnssl = bytes((31, (8 + len(padded)) // 8, 0, 0)) + struct.pack("!I", 120) + padded
    ra += bytes((1, 1)) + peer_mac + bytes((5, 1, 0, 0)) + struct.pack("!I", mtu) + rdnss + dnssl + pio
    bad = bytearray(ra); bad[17] = 0
    frame_write(connection, icmpv6_frame(peer, all_nodes, peer_mac, bytes.fromhex("333300000001"), bad, 255))
    frame_write(connection, icmpv6_frame(peer, all_nodes, peer_mac, bytes.fromhex("333300000001"), ra, 254))
    frame_write(connection, icmpv6_frame(peer, all_nodes, peer_mac, bytes.fromhex("333300000001"), ra, 255))
    check_dad_probe(connection, str(ipaddress.IPv6Address(stable_address("2001:db8:1::"))),
                    skip_router_solicitations=True)
    second = stable_address("2001:db8:2::")
    second_ra = bytearray(ra)
    second_ra[-16:] = ipaddress.IPv6Address("2001:db8:2::").packed
    frame_write(connection, icmpv6_frame(peer, all_nodes, peer_mac, bytes.fromhex("333300000001"), second_ra, 255))
    check_dad_probe(connection, str(ipaddress.IPv6Address(stable_address("2001:db8:2::"))),
                    skip_router_solicitations=True)
    conflict = bytes((136, 0, 0, 0, 0x20, 0, 0, 0)) + second + bytes((2, 1)) + peer_mac
    frame_write(connection, icmpv6_frame(peer, all_nodes, peer_mac, bytes.fromhex("333300000001"), conflict, 255))
    check_dad_probe(connection, stable_address("2001:db8:2::", 1),
                    skip_router_solicitations=True)
    if not global_echo:
        return
    time.sleep(1.2)
    first = stable_address("2001:db8:1::")
    body = b"\x12\x34\0\x01SLAAC"
    frame_write(connection, icmpv6_frame(peer, first, peer_mac, MAC, bytes((128, 0, 0, 0)) + body, 64))
    check_control_reply(frame_read(connection, 5), first, peer, peer_mac, 129, body, 64)


def test_dhcp6_exchange(connection: socket.socket) -> None:
    local = stable_address("fe80::")
    peer = ipaddress.IPv6Address("fe80::1").packed
    all_nodes = ipaddress.IPv6Address("ff02::1").packed
    dhcp_group = ipaddress.IPv6Address("ff02::1:2").packed
    peer_mac = bytes.fromhex("020000000001")
    frame = frame_read(connection, 5)
    if len(frame) < 70 or frame[20:22] != bytes((58, 255)) or frame[22:38] != local or \
            frame[38:54] != ipaddress.IPv6Address("ff02::2").packed or frame[54:56] != bytes((133, 0)):
        raise RuntimeError("missing Router Solicitation before DHCPv6")
    ra = bytearray(16)
    ra[0], ra[5] = 134, 0xc0
    struct.pack_into("!HII", ra, 6, 1800, 30000, 1000)
    ra += bytes((1, 1)) + peer_mac
    frame_write(connection, icmpv6_frame(peer, all_nodes, peer_mac,
        bytes.fromhex("333300000001"), bytes(ra), 255))

    solicitation = frame_read(connection, 5)
    if solicitation[12:14] != b"\x86\xdd" or solicitation[20:22] != bytes((17, 1)) or \
            solicitation[22:38] != local or solicitation[38:54] != dhcp_group or \
            struct.unpack_from("!HH", solicitation, 54) != (546, 547) or \
            checksum(local + dhcp_group + struct.pack("!I3xB", len(solicitation) - 54, 17) + solicitation[54:]):
        raise RuntimeError("invalid DHCPv6 Solicit frame")
    solicit = solicitation[62:]
    if not solicit or solicit[0] != 1:
        raise RuntimeError("invalid DHCPv6 Solicit message")
    xid = solicit[1:4]
    options = dhcp_options(solicit)
    client_id = bytes((0, 3, 0, 1)) + MAC
    if options.get(1) != [client_id] or len(options.get(3, [])) != 1 or \
            len(options.get(8, [])) != 1 or len(options.get(6, [])) != 1 or \
            set(struct.unpack("!HH", options[6][0])) != {23, 24}:
        raise RuntimeError("DHCPv6 Solicit omitted its identity, IA_NA, elapsed time or DNS ORO")
    iaid = options[3][0][:4]
    server_id = bytes((0, 3, 0, 1)) + peer_mac
    address = ipaddress.IPv6Address("2001:db8:55::42").packed
    ia_address = dhcp_option(5, address + struct.pack("!II", 6, 8))
    ia_na = iaid + struct.pack("!II", 2, 4) + ia_address
    dns = ipaddress.IPv6Address("2001:4860::53").packed
    domain_list = b"\x03lan\x04test\x00"
    advertise = b"\x02" + xid + dhcp_option(1, client_id) + dhcp_option(2, server_id) + \
        dhcp_option(3, ia_na) + dhcp_option(23, dns) + dhcp_option(24, domain_list)
    # Exercise the live parser before delivering the valid offer. A wrong
    # transaction ID and a matching but truncated final option must be ignored.
    wrong_xid = (int.from_bytes(xid, "big") + 1) & 0xffffff
    stale_advertise = advertise[:1] + wrong_xid.to_bytes(3, "big") + advertise[4:]
    frame_write(connection, udp6_frame(peer, local, peer_mac, MAC, 547, 546, stale_advertise, 1))
    frame_write(connection, udp6_frame(peer, local, peer_mac, MAC, 547, 546, advertise[:-1], 1))
    frame_write(connection, udp6_frame(peer, local, peer_mac, MAC, 547, 546, advertise, 1))

    request_frame = frame_read(connection, 5)
    if request_frame[20:22] != bytes((17, 1)) or request_frame[22:38] != local or \
            request_frame[38:54] != dhcp_group or struct.unpack_from("!HH", request_frame, 54) != (546, 547):
        raise RuntimeError("invalid DHCPv6 Request frame")
    request = request_frame[62:]
    if not request or request[0] != 3 or request[1:4] == xid:
        raise RuntimeError("DHCPv6 Request did not start a new transaction")
    request_options = dhcp_options(request)
    if request_options.get(1) != [client_id] or request_options.get(2) != [server_id] or \
            request_options.get(3, [b""])[0][:4] != iaid:
        raise RuntimeError("DHCPv6 Request did not select the advertised server and IAID")
    reply = b"\x07" + request[1:4] + dhcp_option(1, client_id) + dhcp_option(2, server_id) + \
        dhcp_option(3, ia_na) + dhcp_option(23, dns) + dhcp_option(24, domain_list)
    other_server_id = bytes((0, 3, 0, 1, 2, 0, 0, 0, 0, 0x7f))
    foreign_reply = reply.replace(dhcp_option(2, server_id), dhcp_option(2, other_server_id), 1)
    frame_write(connection, udp6_frame(peer, local, peer_mac, MAC, 547, 546, foreign_reply, 1))
    frame_write(connection, udp6_frame(peer, local, peer_mac, MAC, 547, 546, reply, 1))
    check_dad_probe(connection, str(ipaddress.IPv6Address(address)))


def answer_ipv4_udp_peer(connection: socket.socket, frame: bytes, peer_mac: bytes,
                         guest_mac: bytes, guest_ip: bytes, server_ip: bytes) -> bool:
    dns_server = bytes((192, 0, 2, 53))
    if len(frame) >= 42 and frame[12:14] == b"\x08\x06" and frame[20:22] == b"\x00\x01" and \
            frame[38:42] in (server_ip, dns_server):
        arp = (b"\x00\x01\x08\x00\x06\x04\x00\x02" + peer_mac + frame[38:42] +
               frame[22:28] + frame[28:32])
        frame_write(connection, frame[6:12] + peer_mac + b"\x08\x06" + arp)
        return False
    if len(frame) >= 42 and frame[12:14] == b"\x08\x00" and frame[23] == 17 and \
            struct.unpack_from("!HH", frame, 34) == (9000, 9001):
        ip_length = struct.unpack_from("!H", frame, 16)[0]
        udp_length = struct.unpack_from("!H", frame, 38)[0]
        payload = frame[42:34 + udp_length]
        valid_payload = payload == b"PING" or (
            len(payload) == 1232 and payload == bytes(i % 251 for i in range(1232)))
        if frame[26:30] != guest_ip or frame[30:34] != server_ip or ip_length != 20 + udp_length or \
                udp_length < 12 or 14 + ip_length > len(frame) or checksum(frame[14:34]) != 0 or checksum(
                frame[26:34] + b"\0\x11" + struct.pack("!H", udp_length) +
                frame[34:34 + udp_length]) != 0 or not valid_payload:
            raise RuntimeError("guest IPv4 UDP request failed checksum or payload validation")
        response = b"PONG" if payload == b"PING" else payload
        frame_write(connection, ipv4_udp_frame(server_ip, guest_ip, peer_mac, guest_mac,
                                               9001, 9000, response))
        return True
    if len(frame) >= 42 and frame[12:14] == b"\x08\x00" and frame[23] == 17 and \
            struct.unpack_from("!H", frame, 36)[0] == 53:
        ip_length = struct.unpack_from("!H", frame, 16)[0]
        udp_length = struct.unpack_from("!H", frame, 38)[0]
        udp_checksum = checksum(frame[26:34] + bytes((0, 17)) + struct.pack("!H", udp_length) +
                                frame[34:34 + udp_length]) if len(frame) >= 42 else -1
        dns_server = bytes((192, 0, 2, 53))
        source_port = struct.unpack_from("!H", frame, 34)[0]
        if frame[26:30] != guest_ip or frame[30:34] != dns_server or \
                not 49152 <= source_port <= 65535 or \
                ip_length != 20 + udp_length or udp_length < 20 or \
                14 + ip_length > len(frame) or checksum(frame[14:34]) != 0 or checksum(
                frame[26:34] + b"\0\x11" + struct.pack("!H", udp_length) +
                frame[34:34 + udp_length]) != 0:
            raise RuntimeError(
                "guest IPv4 DNS request failed address or checksum validation: "
                f"len={len(frame)} ip={frame[26:34].hex()} "
                f"ports={frame[34:38].hex()} lengths={frame[16:18].hex()}/{frame[38:40].hex()} "
                f"ipcheck={checksum(frame[14:34]) if len(frame) >= 34 else -1} "
                f"udpcheck={udp_checksum}")
        query = frame[42:34 + udp_length]
        question = b"\x07example\x04test\0" + struct.pack("!HH", 28, 1)
        if len(query) != 41:
            raise RuntimeError(f"invalid DNS-over-IPv4 query length: {query.hex()}")
        transaction_id = struct.unpack_from("!H", query)[0]
        if struct.unpack_from("!HHHHHH", query) != (transaction_id, 0x0100, 1, 0, 0, 1) or \
                query[12:12 + len(question)] != question:
            raise RuntimeError(f"invalid DNS-over-IPv4 question: {query.hex()}")
        response = bytearray(query[:12 + len(question)])
        struct.pack_into("!HHHHHH", response, 0, transaction_id, 0x8180, 1, 1, 0, 0)
        response += b"\xc0\x0c" + struct.pack("!HHIH", 28, 1, 60, 16) + \
            ipaddress.IPv6Address("2001:db8::42").packed
        frame_write(connection, ipv4_udp_frame(dns_server, guest_ip, peer_mac, guest_mac,
                                               53, struct.unpack_from("!H", frame, 34)[0],
                                               bytes(response)))
        return False
    return False


def test_dhcp4_exchange(connection: socket.socket, process: subprocess.Popen[bytes],
                        selector: selectors.BaseSelector, serial: bytearray,
                        ipv4_udp: bool = False, t2_rebind: bool = False,
                        acd_conflict: bool = False) -> None:
    peer_mac = bytes.fromhex("020000000001")
    server = bytes((192, 0, 2, 1))
    address = bytes((192, 0, 2, 42))
    broadcast = bytes((255, 255, 255, 255))
    udp_client_pass = False

    def answer_ipv4_peer(frame: bytes) -> None:
        nonlocal udp_client_pass
        udp_client_pass |= answer_ipv4_udp_peer(connection, frame, peer_mac, MAC, address, server)

    def read_request(timeout: float = 6) -> tuple[bytes, dict[int, list[bytes]]]:
        frame = frame_read(connection, timeout, include_dhcp4=True,
                           on_skip=answer_ipv4_peer if ipv4_udp else None)
        if len(frame) < 14 + 20 + 8 + 300 or frame[:6] != b"\xff" * 6 or \
                frame[6:12] != MAC or frame[12:14] != b"\x08\x00" or \
                frame[14] != 0x45 or frame[23] != 17 or checksum(frame[14:34]) != 0:
            raise RuntimeError(f"invalid IPv4 DHCP Ethernet/IP frame: {frame.hex()}")
        if frame[26:30] != bytes(4) and frame[26:30] != address:
            raise RuntimeError("DHCPv4 request used an unexpected source address")
        ip_length = struct.unpack_from("!H", frame, 16)[0]
        udp_length = struct.unpack_from("!H", frame, 38)[0]
        if ip_length != 20 + udp_length or udp_length < 8 + 300 or \
                struct.unpack_from("!HH", frame, 34) != (68, 67) or \
                checksum(frame[26:34] + b"\0\x11" + struct.pack("!H", udp_length) +
                         frame[34:34 + udp_length]) != 0:
            raise RuntimeError("DHCPv4 UDP length, ports or checksum are invalid")
        message = frame[42:34 + udp_length]
        if len(message) != 300 or message[0:3] != bytes((1, 1, 6)) or \
                message[28:34] != MAC:
            raise RuntimeError("invalid DHCPv4 BOOTP request identity or size")
        options = dhcp4_options(message)
        if options.get(53) == [b"\x03"] and message[12:16] == address:
            flags = struct.unpack_from("!H", message, 10)[0]
            expected_destination = broadcast if flags == 0x8000 else server
            if frame[30:34] != expected_destination:
                raise RuntimeError("DHCPv4 renewal or Rebind used an unexpected IPv4 destination")
        return message, options

    discover, options = read_request()
    xid = discover[4:8]
    if options.get(53) != [b"\x01"] or options.get(61) != [b"\x01" + MAC] or \
            options.get(50) or options.get(54) or options.get(55) != [bytes((1, 3, 6, 51, 54, 58, 59))]:
        raise RuntimeError("DHCPv4 Discover omitted client identity or parameter request list")

    stale = bytearray(dhcp4_reply(2, (int.from_bytes(xid, "big") ^ 1).to_bytes(4, "big"),
                                  MAC, address, server))
    frame_write(connection, ipv4_udp_frame(server, broadcast, peer_mac, MAC, 67, 68, bytes(stale)))
    offer = dhcp4_reply(2, xid, MAC, address, server)
    frame_write(connection, ipv4_udp_frame(server, broadcast, peer_mac, MAC, 67, 68, offer))
    request, options = read_request()
    if request[4:8] != xid or options.get(53) != [b"\x03"] or \
            options.get(50) != [address] or options.get(54) != [server]:
        raise RuntimeError("DHCPv4 Request did not select the valid Offer")
    ack = dhcp4_reply(5, xid, MAC, address, server)
    frame_write(connection, ipv4_udp_frame(server, broadcast, peer_mac, MAC, 67, 68, ack))

    if acd_conflict:
        probe = frame_read(connection, 5)
        if len(probe) != 42 or probe[:6] != b"\xff" * 6 or probe[12:14] != b"\x08\x06" or \
                probe[20:22] != b"\x00\x01" or probe[28:32] != bytes(4) or probe[38:42] != address:
            raise RuntimeError(f"DHCPv4 lease did not start with an ARP address probe: {probe.hex()}")
        conflict = (MAC + peer_mac + b"\x08\x06" + b"\x00\x01\x08\x00\x06\x04\x00\x02" +
                    peer_mac + address + MAC + address)
        frame_write(connection, conflict)
        wait_serial(process, selector, serial, b"AETHER DHCP4 ADDRESS CONFLICT", 5)
        decline, decline_options = read_request(5)
        if decline_options.get(53) != [b"\x04"] or decline_options.get(50) != [address] or \
                decline_options.get(54) != [server] or decline[12:16] != bytes(4):
            raise RuntimeError("DHCPv4 client did not send a valid DHCPDECLINE for the conflicted address")

        discover, options = read_request(15)
        retry_xid = discover[4:8]
        if retry_xid == xid or options.get(53) != [b"\x01"] or \
                options.get(61) != [b"\x01" + MAC] or options.get(50) or options.get(54):
            raise RuntimeError("DHCPv4 client did not reacquire with a fresh Discover after DHCPDECLINE")
        address = bytes((192, 0, 2, 43))
        retry_offer = dhcp4_reply(2, retry_xid, MAC, address, server)
        frame_write(connection, ipv4_udp_frame(server, broadcast, peer_mac, MAC, 67, 68, retry_offer))
        retry_request, retry_options = read_request()
        if retry_request[4:8] != retry_xid or retry_options.get(53) != [b"\x03"] or \
                retry_options.get(50) != [address] or retry_options.get(54) != [server]:
            raise RuntimeError("DHCPv4 client did not select the post-conflict replacement address")
        retry_ack = dhcp4_reply(5, retry_xid, MAC, address, server)
        frame_write(connection, ipv4_udp_frame(server, broadcast, peer_mac, MAC, 67, 68, retry_ack))
    wait_serial(process, selector, serial, b"AETHER DHCP4 LEASE ACK", 8)

    renew, options = read_request(6)
    renew_xid = renew[4:8]
    if renew_xid == xid or renew[12:16] != address or renew[10:12] != bytes(2) or \
            options.get(53) != [b"\x03"] or options.get(50) or options.get(54):
        raise RuntimeError("DHCPv4 T1 renewal fields or transaction ID are invalid")
    renewed_ack = dhcp4_reply(5, renew_xid, MAC, address, server)
    frame_write(connection, ipv4_udp_frame(server, address, peer_mac, MAC, 67, 68, renewed_ack))
    wait_serial(process, selector, serial, b"AETHER DHCP4 LEASE RENEWED", 5)

    if t2_rebind:
        # Let the next lease renewal go unanswered and verify the client broadcasts
        # a Rebind without a Server Identifier when T2 expires.
        renewed_marker = b"AETHER DHCP4 LEASE RENEWED"
        renewed_count = serial.count(renewed_marker)
        rebind_deadline = time.monotonic() + 14
        rebind: bytes | None = None
        while time.monotonic() < rebind_deadline:
            request, candidate_options = read_request(rebind_deadline - time.monotonic())
            if candidate_options.get(53) != [b"\x03"] or request[12:16] != address or \
                    candidate_options.get(50) or candidate_options.get(54):
                raise RuntimeError("DHCPv4 renewal changed identity or requested/server address")
            flags = struct.unpack_from("!H", request, 10)[0]
            if flags == 0x8000:
                if request[4:8] == renew_xid:
                    raise RuntimeError("DHCPv4 T2 Rebind reused the T1 transaction ID")
                rebind = request
                break
            if flags != 0:
                raise RuntimeError(f"DHCPv4 renewal used unexpected flags: {flags:#06x}")
        if rebind is None:
            raise TimeoutError("DHCPv4 client did not broadcast a T2 Rebind")
        new_server = bytes((192, 0, 2, 2))
        rebind_ack = dhcp4_reply(5, rebind[4:8], MAC, address, new_server)
        frame_write(connection, ipv4_udp_frame(new_server, broadcast, peer_mac, MAC, 67, 68, rebind_ack))
        renewed_deadline = time.monotonic() + 5
        while serial.count(renewed_marker) <= renewed_count and time.monotonic() < renewed_deadline:
            if selector.select(0.05):
                assert process.stdout is not None
                chunk = os.read(process.stdout.fileno(), 4096)
                if chunk:
                    serial.extend(chunk)
            if process.poll() is not None:
                break
        if serial.count(renewed_marker) <= renewed_count:
            raise RuntimeError(f"DHCPv4 client did not accept the T2 Rebind ACK; serial:\n{serial.decode(errors='replace')}")

    if ipv4_udp:
        deadline = time.monotonic() + 15
        marker = b"AETHER IPV4 DNS CLIENT PASS"
        pending_frame_bytes = bytearray()
        while marker not in serial and time.monotonic() < deadline:
            readable, _, _ = select.select([connection], [], [], 0.05)
            if readable:
                try:
                    chunk = connection.recv(65536, socket.MSG_DONTWAIT)
                except BlockingIOError:
                    chunk = b""
                pending_frame_bytes.extend(chunk)
                while len(pending_frame_bytes) >= 4:
                    frame_size = struct.unpack_from("!I", pending_frame_bytes)[0]
                    if frame_size < 14 or frame_size > 2048:
                        raise RuntimeError(f"invalid QEMU socket frame length: {frame_size}")
                    if len(pending_frame_bytes) < 4 + frame_size:
                        break
                    frame = bytes(pending_frame_bytes[4:4 + frame_size])
                    del pending_frame_bytes[:4 + frame_size]
                    answer_ipv4_peer(frame)
            if selector.select(0.05):
                assert process.stdout is not None
                chunk = os.read(process.stdout.fileno(), 4096)
                if chunk:
                    serial.extend(chunk)
            if process.poll() is not None:
                break
        if marker not in serial or not udp_client_pass:
            raise RuntimeError(f"IPv4 UDP/DNS round trips failed; serial:\n{serial.decode(errors='replace')}")


def receive_dhcp6(connection: socket.socket, expected_type: int) -> tuple[bytes, dict[int, list[bytes]]]:
    frame = frame_read(connection, 8)
    group = ipaddress.IPv6Address("ff02::1:2").packed
    local = stable_address("fe80::")
    if len(frame) < 66 or frame[12:14] != b"\x86\xdd" or frame[20:22] != bytes((17, 1)) or \
            frame[22:38] != local or frame[38:54] != group or \
            struct.unpack_from("!HH", frame, 54) != (546, 547) or \
            checksum(local + group + struct.pack("!I3xB", len(frame) - 54, 17) + frame[54:]):
        raise RuntimeError("invalid DHCPv6 client exchange frame")
    message = frame[62:]
    if len(message) < 4 or message[0] != expected_type:
        raise RuntimeError(f"expected DHCPv6 type {expected_type}, received {message[0] if message else 'empty'}")
    return message, dhcp_options(message)


def send_dhcp6_reply(connection: socket.socket, request: bytes, options: dict[int, list[bytes]],
                     server_id: bytes, address: bytes, peer: bytes, peer_mac: bytes) -> None:
    local = stable_address("fe80::")
    client_id = options.get(1, [b""])[0]
    iaid = options.get(3, [b""])[0][:4]
    if len(client_id) != 10 or len(iaid) != 4:
        raise RuntimeError("DHCPv6 renewal lost its client identity or IAID")
    ia_address = dhcp_option(5, address + struct.pack("!II", 6, 8))
    ia_na = iaid + struct.pack("!II", 2, 4) + ia_address
    dns = ipaddress.IPv6Address("2001:4860::53").packed
    domain_list = b"\x03lan\x04test\x00"
    reply = b"\x07" + request[1:4] + dhcp_option(1, client_id) + dhcp_option(2, server_id) + \
        dhcp_option(3, ia_na) + dhcp_option(23, dns) + dhcp_option(24, domain_list)
    frame_write(connection, udp6_frame(peer, local, peer_mac, MAC, 547, 546, reply, 1))



def test_dhcp6_information(connection: socket.socket) -> None:
    local = stable_address("fe80::")
    peer = ipaddress.IPv6Address("fe80::1").packed
    peer_mac = bytes.fromhex("020000000001")
    solicitation = frame_read(connection, 5)
    if solicitation[20:22] != bytes((58, 255)) or solicitation[22:38] != local or \
            solicitation[38:54] != ipaddress.IPv6Address("ff02::2").packed or solicitation[54:56] != bytes((133, 0)):
        raise RuntimeError("missing Router Solicitation before DHCPv6 Information-request")
    ra = bytearray(16)
    ra[0], ra[5] = 134, 0x40
    struct.pack_into("!HII", ra, 6, 1800, 30000, 1000)
    ra += bytes((1, 1)) + peer_mac
    frame_write(connection, icmpv6_frame(peer, ipaddress.IPv6Address("ff02::1").packed, peer_mac,
        bytes.fromhex("333300000001"), bytes(ra), 255))

    request, options = receive_dhcp6(connection, 11)
    client_id = bytes((0, 3, 0, 1)) + MAC
    if options.get(1) != [client_id] or 3 in options or options.get(6) != [struct.pack("!HHHH", 23, 24, 26, 32)]:
        raise RuntimeError("Information-request must omit IA_NA and request DNS, search and refresh timing")
    server_id = bytes((0, 3, 0, 1)) + peer_mac
    dns = ipaddress.IPv6Address("2001:4860::53").packed
    domain_list = b"\x03lan\x04test\x00"
    refresh = struct.pack("!I", 600)
    reply = b"\x07" + request[1:4] + dhcp_option(1, client_id) + dhcp_option(2, server_id) + \
        dhcp_option(23, dns) + dhcp_option(24, domain_list) + dhcp_option(32, refresh)
    frame_write(connection, udp6_frame(peer, local, peer_mac, MAC, 547, 546, reply, 1))


def test_dhcp6_lease_lifecycle(connection: socket.socket) -> None:
    peer = ipaddress.IPv6Address("fe80::1").packed
    peer_mac = bytes.fromhex("020000000001")
    address = ipaddress.IPv6Address("2001:db8:55::42").packed
    first_server = bytes((0, 3, 0, 1)) + peer_mac
    renewed_server = bytes((0, 3, 0, 1, 2, 0, 0, 0, 0, 9))
    renew, options = receive_dhcp6(connection, 5)
    if 2 not in options or options[2] != [first_server] or 3 not in options or \
            options[3][0][12:16] != bytes((0, 5, 0, 24)) or options[3][0][16:32] != address:
        raise RuntimeError("DHCPv6 Renew did not retain the server and IA_NA binding")
    send_dhcp6_reply(connection, renew, options, first_server, address, peer, peer_mac)

    request, options = receive_dhcp6(connection, 5)
    if 2 not in options or options[2] != [first_server]:
        raise RuntimeError("DHCPv6 follow-up Renew lost its current server")
    # Do not answer this Renew: the client must leave the old-server exchange at T2.
    rebind, options = receive_dhcp6(connection, 6)
    if 2 in options or 3 not in options or options[3][0][12:16] != bytes((0, 5, 0, 24)) or \
            options[3][0][16:32] != address:
        raise RuntimeError("DHCPv6 Rebind included a ServerID or lost the IA_NA binding")
    send_dhcp6_reply(connection, rebind, options, renewed_server, address, peer, peer_mac)

    renew, options = receive_dhcp6(connection, 5)
    if options.get(2) != [renewed_server]:
        raise RuntimeError("DHCPv6 Rebind Reply did not update the selected server")
    send_dhcp6_reply(connection, renew, options, renewed_server, address, peer, peer_mac)


def check_neighbor_probe(connection: socket.socket, number: int) -> float:
    frame = frame_read(connection, 5)
    received_at = time.monotonic()
    local = stable_address("fe80::")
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
    return received_at


def test_neighbor_resolution(connection: socket.socket) -> None:
    local = stable_address("fe80::")
    peer = ipaddress.IPv6Address("fe80::1").packed
    peer_mac = bytes.fromhex("020000000001")
    # Router Advertisement carried this link-layer address, so the first
    # resolution must hit the cache without emitting a multicast solicitation.
    advertisement = bytes((136, 0, 0, 0, 0x60, 0, 0, 0)) + peer + bytes((2, 1)) + peer_mac
    wrong_mac = bytes.fromhex("020000000099")
    invalid = advertisement[:-6] + wrong_mac
    frame_write(connection, icmpv6_frame(peer, local, wrong_mac, MAC, invalid, 254))
    frame_write(connection, icmpv6_frame(peer, local, peer_mac, MAC, advertisement, 255))

    global_peer = ipaddress.IPv6Address("2001:db8:1::1").packed
    frame = frame_read(connection, 12)
    multicast = ipaddress.IPv6Address("ff02::1:ff00:1").packed
    if len(frame) < 86 or frame[:6] != bytes.fromhex("3333ff000001") or frame[6:12] != MAC or \
            frame[22:38] != local or frame[38:54] != multicast or frame[54:56] != bytes((135, 0)) or \
            frame[62:78] != global_peer or checksum(local + multicast + struct.pack("!I3xB", 32, 58) + frame[54:86]):
        raise RuntimeError(f"invalid global neighbor solicitation: {frame.hex()}")
    global_advertisement = bytes((136, 0, 0, 0, 0x60, 0, 0, 0)) + global_peer + bytes((2, 1)) + peer_mac
    frame_write(connection, icmpv6_frame(global_peer, local, peer_mac, MAC, global_advertisement, 255))
    probe_times = [check_neighbor_probe(connection, 2) for _ in range(3)]
    retry_interval = probe_times[1] - probe_times[0]
    if not 0.12 <= retry_interval <= 0.8:
        raise RuntimeError(f"advertised neighbor retry interval was not applied: {retry_interval:.3f}s")
    frame = frame_read(connection, 45)
    if len(frame) < 86 or frame[:6] != peer_mac or frame[6:12] != MAC or \
            frame[22:38] != local or frame[38:54] != peer or frame[20:22] != bytes((58, 255)) or \
            frame[54:56] != bytes((135, 0)) or frame[62:78] != peer or \
            checksum(local + peer + struct.pack("!I3xB", 32, 58) + frame[54:86]):
        raise RuntimeError(f"invalid unicast reachability probe: {frame.hex()}")
    frame_write(connection, icmpv6_frame(peer, local, peer_mac, MAC, advertisement, 255))


def test_udp_transport(connection: socket.socket, process: subprocess.Popen[bytes],
                       selector: selectors.BaseSelector, serial: bytearray, large: bool = False) -> None:
    local = stable_address("2001:db8:1::")
    link_local = stable_address("fe80::")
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
    frame_write(connection, ipv6_fragment_frame(peer, local, peer_mac, MAC, 17,
                                                bytes(udp[8:]), 0xa37e2159, 8, False))
    frame_write(connection, ipv6_fragment_frame(peer, local, peer_mac, MAC, 17,
                                                bytes(udp[:8]), 0xa37e2159, 0, True))


def test_dns_transport(connection: socket.socket, process: subprocess.Popen[bytes],
                       selector: selectors.BaseSelector, serial: bytearray) -> None:
    local = stable_address("2001:db8:1::")
    peer = ipaddress.IPv6Address("2001:db8:1::1").packed
    link_local = stable_address("fe80::")
    peer_mac = bytes.fromhex("020000000001")
    query_tail = bytes.fromhex("01000001000000000001") + b"\x07example\x04test\x00" + \
        struct.pack("!HH", 28, 1) + b"\x00\x00\x29\x04\xd0\x00\x00\x00\x00\x00\x00"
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
    response = bytearray(query[:-11])
    struct.pack_into("!H", response, 2, 0x8180)
    struct.pack_into("!H", response, 6, 2)
    struct.pack_into("!H", response, 10, 1)
    alias_offset = len(response) + 12
    alias = b"\x05alias\xc0\x14"
    response += struct.pack("!HHHIH", 0xc00c, 5, 1, 60, len(alias)) + alias
    address = ipaddress.IPv6Address("2001:db8::42").packed
    response += struct.pack("!HHHIH", 0xc000 | alias_offset, 28, 1, 120, 16) + address
    response += b"\x00\x00\x29\x04\xd0\x00\x00\x00\x00\x00\x00"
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
        truncated = bytearray(truncated_query[62:-11])
        struct.pack_into("!H", truncated, 2, 0x8380)
        struct.pack_into("!H", truncated, 10, 0)
        send_response(truncated)
        test_dns_tcp_exchange(connection, local, peer, peer_mac, truncated_query[62:-11], port, mode)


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
    if flags not in (2, 0xc2) or data:
        raise RuntimeError(f"invalid DNS TCP SYN; flags={flags:#x} data={data!r}")
    client = (seq + 1) & 0xffffffff
    server = 12000
    send(server, client, 0x52 if flags == 0xc2 else 0x12)
    server += 1
    for _ in range(8):
        seq, ack, flags, data = receive()
        if data:
            break
    else:
        raise RuntimeError("missing DNS TCP query")
    tcp_query = bytearray(query)
    struct.pack_into("!H", tcp_query, 10, 0)  # The EDNS OPT record was removed.
    framed_query = struct.pack("!H", len(tcp_query)) + tcp_query
    if seq != client or ack != server or data != framed_query:
        raise RuntimeError(
            "invalid length-prefixed DNS TCP query: "
            f"seq={seq:#x} expected={client:#x} ack={ack:#x} expected_ack={server:#x} "
            f"data={data.hex()} expected={framed_query.hex()}"
        )
    client = (client + len(data)) & 0xffffffff
    response = bytearray(tcp_query)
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
    local = stable_address("2001:db8:1::")
    link_local = stable_address("fe80::")
    peer = ipaddress.IPv6Address("2001:db8:1::1").packed
    peer_mac = bytes.fromhex("020000000001")
    solicitation = frame_read(connection, 5)
    if len(solicitation) < 86 or solicitation[54] != 135 or solicitation[62:78] != peer:
        raise RuntimeError("TCP did not resolve the next hop")
    advertisement = bytes((136, 0, 0, 0, 0x60, 0, 0, 0)) + peer + bytes((2, 1)) + peer_mac
    frame_write(connection, icmpv6_frame(peer, link_local, peer_mac, MAC, advertisement, 255))

    last_options: dict[int, bytes] = {}
    peer_timestamp = 5000
    last_traffic_class = 0
    last_urgent_pointer = 0

    def receive(timeout: float = 5) -> tuple[int, int, int, int, int, bytes]:
        nonlocal last_options, last_traffic_class, last_urgent_pointer
        while True:
            frame = frame_read(connection, timeout)
            if len(frame) >= 86 and frame[12:14] == b"\x86\xdd" and frame[20] == 58 and \
                    frame[54] == 135 and frame[62:78] == peer:
                response = bytes((136, 0, 0, 0, 0x60, 0, 0, 0)) + peer + bytes((2, 1)) + peer_mac
                frame_write(connection, icmpv6_frame(peer, link_local, peer_mac, MAC, response, 255))
                continue
            break
        if len(frame) < 74 or frame[:6] != peer_mac or frame[6:12] != MAC or frame[20] != 6 or \
                frame[22:38] != local or frame[38:54] != peer:
            raise RuntimeError(f"invalid outbound TCP frame: length={len(frame)} eth_dst={frame[:6].hex()} "
                               f"eth_src={frame[6:12].hex()} next={frame[20] if len(frame) > 20 else -1} "
                               f"ip_src={frame[22:38].hex() if len(frame) >= 38 else ''} "
                               f"ip_dst={frame[38:54].hex() if len(frame) >= 54 else ''}")
        tcp = frame[54:]
        last_traffic_class = ((frame[14] & 0x0f) << 4) | (frame[15] >> 4)
        last_urgent_pointer = struct.unpack_from("!H", tcp, 18)[0]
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
             scale: int | None = None, window: int = 4096, timestamp: int | None = None,
             traffic_class: int = 0, urgent_pointer: int = 0) -> None:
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
                                    ((20 + len(options)) // 4 << 12) | flags, window, 0, urgent_pointer) + options + data)
        struct.pack_into("!H", tcp, 16, checksum(peer + local + struct.pack("!I3xB", len(tcp), 6) + tcp))
        header = bytearray(40)
        header[0] = 0x60 | (traffic_class >> 4)
        header[1] = (traffic_class & 15) << 4
        header[6], header[7] = 6, 64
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
    if syn[:2] != (40000, 8080) or syn[3:5] != (0, 0xc2) or syn[5] or \
            last_options.get(2) != struct.pack("!H", 1220) or 4 not in last_options or \
            last_options.get(3) != b"\x00" or len(last_options.get(8, b"")) != 8:
        raise RuntimeError("invalid TCP SYN")
    peer_seq = 0x12345678
    send(8080, 40000, peer_seq, 0, 0xc2, mss=1024, sack_permitted=True, scale=3)
    simultaneous = until(0x12)
    if simultaneous[:2] != (40000, 8080) or simultaneous[2] != syn[2] or \
            simultaneous[3] != peer_seq + 1 or simultaneous[4] & 0xc0 != 0x40:
        raise RuntimeError("invalid simultaneous-open SYN-ACK")
    send(8080, 40000, peer_seq + 1, syn[2] + 1, 0x10)
    first = until(data=True)
    if first[:4] != (40000, 8080, (syn[2] + 1) & 0xffffffff, peer_seq + 1) or first[5] != b"hello" or \
            last_traffic_class & 3 != 2:
        raise RuntimeError("invalid TCP data")
    # Withhold the ACK and verify retransmission of the same bytes and sequence.
    retry = until(data=True)
    if retry != first:
        raise RuntimeError("TCP retransmission changed the segment")
    # Deliver the tail first. The guest must acknowledge the gap without
    # exposing the tail to the application, then deliver the assembled data.
    send(8080, 40000, peer_seq + 3, syn[2] + 6, 0x18, b"rld", traffic_class=3)
    for _ in range(16):
        gap_ack = until(0x10)
        if gap_ack[:2] == (40000, 8080) and gap_ack[3] == peer_seq + 1 and gap_ack[4] & 0x40:
            break
    else:
        raise RuntimeError("missing TCP gap acknowledgement")
    if last_options.get(5) != struct.pack("!II", peer_seq + 3, peer_seq + 6):
        raise RuntimeError("missing TCP selective acknowledgement for gap")
    if struct.unpack_from("!I", last_options[8], 4)[0] != 5001:
        raise RuntimeError("out-of-order TCP timestamp replaced the echo")
    send(8080, 40000, peer_seq + 4, syn[2] + 6, 0x18, b"l")
    duplicate_ack = until(0x10)
    if duplicate_ack[3] != peer_seq + 1 or last_options.get(5) != struct.pack(
            "!IIII", peer_seq + 4, peer_seq + 5, peer_seq + 3, peer_seq + 6):
        raise RuntimeError("missing DSACK for duplicate out-of-order TCP data")
    send(8080, 40000, peer_seq + 1, syn[2] + 6, 0x18, b"xx", timestamp=4999)
    stale_ack = until(0x10)
    if stale_ack[3] != peer_seq + 1:
        raise RuntimeError("stale TCP timestamp passed PAWS")
    send(8080, 40000, peer_seq + 1, syn[2] + 6, 0x38, b"wo", urgent_pointer=3)
    fin = until(1)
    if fin[:4] != (40000, 8080, (syn[2] + 6) & 0xffffffff, peer_seq + 6):
        raise RuntimeError("invalid TCP FIN")
    first_fin_ack = fin[2] + 1
    send(8080, 40000, peer_seq + 1, first_fin_ack, 0x18, b"wo")
    old_duplicate_ack = until(0x10)
    if old_duplicate_ack[3] != peer_seq + 6 or last_options.get(5) != struct.pack(
            "!II", peer_seq + 1, peer_seq + 3):
        raise RuntimeError("missing DSACK below cumulative TCP acknowledgement")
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
    if pong[:4] != (40001, 8081, (synack[2] + 1) & 0xffffffff, 7005) or pong[5] != b"pong" or \
            not pong[4] & 0x20 or last_urgent_pointer != 4:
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
    send(8080, 40200, remote, base, 0x52, mss=50, sack_permitted=True, scale=0, window=50)
    first = until(data=True)
    if first[:2] != (40200, 8080) or first[2] != base or len(first[5]) != 50:
        raise RuntimeError("bulk TCP did not respect its initial one-MSS window")
    # Open a two-MSS receiver window. The sender fills it; the first of those
    # packets is lost while the second is retained to produce a duplicate ACK.
    send(8080, 40200, remote + 1, base + 50, 0x10, window=100)
    staged = []
    staged_length = 0
    while staged_length < 100:
        packet = until(data=True)
        if packet[:2] != (40200, 8080) or not packet[5] or len(packet[5]) > 50 or \
                packet[2] != base + 50 + staged_length:
            raise RuntimeError(f"bulk TCP did not fill the two-MSS test window: "
                               f"{(packet[2], len(packet[5]))} after {staged_length} bytes")
        staged.append(packet)
        staged_length += len(packet[5])
    sacked_start = base + 50 + len(staged[0][5])
    initial_end = base + 50 + staged_length
    # Grow the advertised window only with each duplicate ACK. This leaves no
    # normal send room and makes both new segments observable as Limited Transmit.
    send(8080, 40200, remote + 1, base + 50, 0x10,
         sacks=[(sacked_start, initial_end)], window=staged_length + 50)
    limited_first = until(data=True)
    if limited_first[:2] != (40200, 8080) or limited_first[2] != initial_end or \
            len(limited_first[5]) != 50 or limited_first[5] != \
            bytes(i % 251 for i in range(initial_end - base, initial_end - base + 50)):
        raise RuntimeError(f"first duplicate ACK did not trigger Limited Transmit: "
                           f"seq={limited_first[2]} length={len(limited_first[5])} "
                           f"expected={initial_end} staged={[(p[2], len(p[5])) for p in staged]}")
    send(8080, 40200, remote + 1, base + 50, 0x10,
         sacks=[(sacked_start, initial_end + 50)], window=staged_length + 100)
    limited_second = until(data=True)
    if limited_second[:2] != (40200, 8080) or limited_second[2] != initial_end + 50 or \
            len(limited_second[5]) != 50 or limited_second[5] != \
            bytes(i % 251 for i in range(initial_end - base + 50, initial_end - base + 100)):
        raise RuntimeError(f"second duplicate ACK did not trigger Limited Transmit: "
                           f"seq={limited_second[2]} length={len(limited_second[5])} "
                           f"expected={initial_end + 50} staged={[(p[2], len(p[5])) for p in staged]}")
    send(8080, 40200, remote + 1, base + 50, 0x10,
         sacks=[(sacked_start, initial_end + 100)], window=staged_length + 100)
    fast_retransmit = until(data=True)
    if fast_retransmit[:2] != (40200, 8080) or fast_retransmit[2] != base + 50 or \
            fast_retransmit[5] != staged[0][5]:
        raise RuntimeError("third duplicate ACK did not retransmit the missing first segment")
    rto_retransmit = until(data=True)
    if rto_retransmit[:2] != fast_retransmit[:2] or rto_retransmit[2] != fast_retransmit[2] or \
            rto_retransmit[5] != fast_retransmit[5]:
        raise RuntimeError(f"TCP recovery emitted another segment before the expected RTO: "
                           f"first={(fast_retransmit[2], len(fast_retransmit[5]))}, "
                           f"next={(rto_retransmit[2], len(rto_retransmit[5]))}")
    # The timeout clears the SACK scoreboard but retains the recovery point.
    # Fresh SACKs below that point must not start another recovery episode.
    send(8080, 40200, remote + 1, base + 50, 0x10,
         sacks=[(sacked_start, initial_end + 100)], window=staged_length + 100)
    try:
        unexpected = receive(0.15)
    except TimeoutError:
        pass
    else:
        raise RuntimeError(f"fresh SACK below the RTO RecoveryPoint triggered output: {unexpected[:5]}")
    covered = base + 150 + staged_length
    send(8080, 40200, remote + 1, covered, 0x50, window=staged_length + 100)
    received = bytearray(1500)
    received[:covered - base] = b"\x01" * (covered - base)
    contiguous = covered - base
    dropped = 50
    duplicate_acks = 3
    repaired = True
    saw_selective_ack = True
    ecn_marked = True
    saw_cwr = False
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
        if flags & 0x80:
            if last_traffic_class & 3 != 2:
                raise RuntimeError("TCP CWR data was not ECN-capable")
            saw_cwr = True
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
        mark_ecn = repaired and not ecn_marked
        send(8080, 40200, remote + 1, base + contiguous, 0x50 if mark_ecn else 0x10,
             sacks=blocks, window=100)
        if mark_ecn:
            ecn_marked = True
    else:
        raise RuntimeError("bulk TCP did not finish")
    if not saw_selective_ack:
        raise RuntimeError("bulk TCP did not exercise selective acknowledgements")
    if not ecn_marked or not saw_cwr:
        raise RuntimeError("TCP did not echo CE congestion or acknowledge ECE with CWR")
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

    # A tuple without a listener or connection must receive a stateless reset.
    closed_sequence = 0x31415926
    send(8080, 41000, closed_sequence, 0, 0x02)
    reset = until(0x14)
    if reset[:5] != (41000, 8080, 0, closed_sequence + 1, 0x14) or reset[5]:
        raise RuntimeError("closed TCP port did not acknowledge an unacknowledged SYN with RST")
    closed_ack = 0x27182818
    send(8080, 41001, 0x01020304, closed_ack, 0x10, b"x")
    reset = until(0x04)
    if reset[:5] != (41001, 8080, closed_ack, 0, 0x04) or reset[5]:
        raise RuntimeError("closed TCP port did not reset an acknowledged segment")
    syn_data_sequence = 0x10203040
    send(8080, 41002, syn_data_sequence, 0, 0x02, b"syn-data")
    reset = until(0x14)
    if reset[:5] != (41002, 8080, 0, syn_data_sequence + 1 + len(b"syn-data"), 0x14):
        raise RuntimeError("closed TCP port did not count SYN and payload in its reset acknowledgement")
    fin_data_sequence = 0x50607080
    send(8080, 41003, fin_data_sequence, 0, 0x01, b"fin-data")
    reset = until(0x14)
    if reset[:5] != (41003, 8080, 0, fin_data_sequence + 1 + len(b"fin-data"), 0x14):
        raise RuntimeError("closed TCP port did not count FIN and payload in its reset acknowledgement")
    send(8080, 41004, 0x11223344, 0, 0x04)
    try:
        frame_read(connection, 0.15)
    except TimeoutError:
        pass
    else:
        raise RuntimeError("incoming RST triggered a reset response")


def test_tcp_pmtu_transport(connection: socket.socket, process: subprocess.Popen[bytes],
                           selector: selectors.BaseSelector, serial: bytearray) -> None:
    local = stable_address("2001:db8:1::")
    link_local = stable_address("fe80::")
    peer = ipaddress.IPv6Address("2001:db8:1::1").packed
    peer_mac = bytes.fromhex("020000000001")
    solicitation = frame_read(connection, 5)
    if len(solicitation) < 86 or solicitation[54] != 135 or solicitation[62:78] != peer:
        raise RuntimeError("PMTU TCP did not resolve its next hop")
    advertisement = bytes((136, 0, 0, 0, 0x60, 0, 0, 0)) + peer + bytes((2, 1)) + peer_mac
    frame_write(connection, icmpv6_frame(peer, link_local, peer_mac, MAC, advertisement, 255))

    last_timestamp = 0

    def receive(timeout: float = 5) -> tuple[bytes, int, int, int, int, bytes, int]:
        nonlocal last_timestamp
        while True:
            frame = frame_read(connection, timeout)
            if len(frame) >= 86 and frame[12:14] == b"\x86\xdd" and frame[20] == 58 and \
                    frame[54] == 135 and frame[62:78] == peer:
                frame_write(connection, icmpv6_frame(peer, link_local, peer_mac, MAC,
                    bytes((136, 0, 0, 0, 0x60, 0, 0, 0)) + peer + bytes((2, 1)) + peer_mac, 255))
                continue
            break
        if len(frame) < 74 or frame[:6] != peer_mac or frame[6:12] != MAC or frame[20] != 6 or \
                frame[22:38] != local or frame[38:54] != peer:
            raise RuntimeError("invalid PMTU TCP frame")
        tcp = frame[54:]
        header = (tcp[12] >> 4) * 4
        if header < 20 or header > len(tcp) or checksum(local + peer + struct.pack("!I3xB", len(tcp), 6) + tcp):
            raise RuntimeError("invalid PMTU TCP checksum or header")
        src, dst, seq, ack = struct.unpack_from("!HHII", tcp)
        timestamp_echo = 0
        at = 20
        while at < header:
            kind = tcp[at]
            if kind == 0: break
            if kind == 1: at += 1; continue
            if at + 2 > header or tcp[at + 1] < 2 or at + tcp[at + 1] > header:
                raise RuntimeError("invalid PMTU TCP option")
            size = tcp[at + 1]
            if kind == 8 and size == 10:
                last_timestamp = struct.unpack_from("!I", tcp, at + 2)[0]
                timestamp_echo = struct.unpack_from("!I", tcp, at + 6)[0]
            at += size
        return frame, src, dst, seq, ack, tcp[header:], timestamp_echo

    def send(seq: int, ack: int, flags: int, window: int = 4096, timestamp: int = 0) -> None:
        options = struct.pack("!BBII", 8, 10, timestamp, last_timestamp)
        options += bytes((-len(options)) % 4)
        tcp = bytearray(struct.pack("!HHIIHHHH", 8080, 40300, seq & 0xffffffff, ack & 0xffffffff,
            ((20 + len(options)) // 4 << 12) | flags, window, 0, 0) + options)
        struct.pack_into("!H", tcp, 16, checksum(peer + local + struct.pack("!I3xB", len(tcp), 6) + tcp))
        header = bytearray(40)
        header[0], header[6], header[7] = 0x60, 6, 64
        struct.pack_into("!H", header, 4, len(tcp))
        header[8:24], header[24:40] = peer, local
        frame_write(connection, MAC + peer_mac + b"\x86\xdd" + header + tcp)

    syn_frame, src, dst, isn, _, payload, _ = receive()
    if (src, dst, payload) != (40300, 8080, b""):
        raise RuntimeError("missing PMTU TCP SYN")
    syn_timestamp = 0
    tcp = syn_frame[54:]
    at = 20
    while at < (tcp[12] >> 4) * 4:
        kind = tcp[at]
        if kind == 0: break
        if kind == 1: at += 1; continue
        size = tcp[at + 1]
        if kind == 8 and size == 10:
            syn_timestamp = struct.unpack_from("!I", tcp, at + 2)[0]
            last_timestamp = syn_timestamp
        at += size
    advertised_mss = None
    at = 20
    while at < (tcp[12] >> 4) * 4:
        kind = tcp[at]
        if kind == 0: break
        if kind == 1: at += 1; continue
        size = tcp[at + 1]
        if kind == 2 and size == 4:
            advertised_mss = struct.unpack_from("!H", tcp, at + 2)[0]
            break
        at += size
    if advertised_mss != 1440:
        raise RuntimeError(f"1500-byte RA MTU did not produce a 1440-byte SYN MSS: {advertised_mss}")
    peer_sequence = 0x7634ac20
    options = struct.pack("!BBH", 2, 4, 1440) + bytes((3, 3, 0)) + b"\x04\x02" + \
        struct.pack("!BBII", 8, 10, 7000, syn_timestamp) + b"\x01"
    tcp_synack = bytearray(struct.pack("!HHIIHHHH", 8080, 40300, peer_sequence, isn + 1,
        ((20 + len(options)) // 4 << 12) | 0x12, 1, 0, 0) + options)
    struct.pack_into("!H", tcp_synack, 16,
        checksum(peer + local + struct.pack("!I3xB", len(tcp_synack), 6) + tcp_synack))
    header = bytearray(40)
    header[0], header[6], header[7] = 0x60, 6, 64
    struct.pack_into("!H", header, 4, len(tcp_synack))
    header[8:24], header[24:40] = peer, local
    frame_write(connection, MAC + peer_mac + b"\x86\xdd" + header + tcp_synack)
    wait_serial(process, selector, serial, b"AETHER TCP PMTU QUEUED", 5)
    send(peer_sequence + 1, isn + 1, 0x10, window=1400, timestamp=7001)

    first = None
    for _ in range(8):
        packet = receive()
        if packet[1:3] == (40300, 8080) and packet[5]:
            first = packet
            break
    if first is None:
        raise RuntimeError("PMTU TCP client sent no data")
    frame, src, dst, first_sequence, ack, data, _ = first
    base_sequence = first_sequence
    received = 0
    if len(data) == 1 and len(frame) - 14 <= 1280:
        if data != b"\0":
            raise RuntimeError("unexpected TCP zero-window probe payload")
        send(peer_sequence + 1, first_sequence + 1, 0x10, window=1400, timestamp=7002)
        received = 1
        for _ in range(8):
            first = receive()
            if first[1:3] == (40300, 8080) and first[5] and len(first[5]) > 1:
                break
        else:
            raise RuntimeError("window update did not release the queued TCP data")
        frame, src, dst, first_sequence, ack, data, _ = first
    if (src, dst) != (40300, 8080) or first_sequence != (base_sequence + received) & 0xffffffff or \
            len(frame) - 14 <= 1280 or len(data) < 1300 - received:
        raise RuntimeError(f"first TCP segment did not exceed the later PMTU: frame={len(frame)} data={len(data)}")
    if data != bytes((received + i) % 251 for i in range(len(data))):
        raise RuntimeError("initial PMTU TCP payload pattern is invalid")
    quote = frame[14:62]
    pmtu = struct.pack("!BBHI", 2, 0, 0, 1280) + quote
    frame_write(connection, icmpv6_frame(peer, local, peer_mac, MAC, pmtu, 64))

    reassembled = bytearray(1500)
    present = bytearray(1500)
    if received:
        present[0] = 1
    contiguous = received
    saw_resegmented_data = False
    timestamp = 7002 + received
    for _ in range(16):
        packet = receive()
        frame, src, dst, sequence, ack, data, _ = packet
        if (src, dst) != (40300, 8080) or not data:
            continue
        offset = (sequence - base_sequence) & 0xffffffff
        if offset + len(data) > 1500 or len(data) > 1184 or \
                data != bytes((offset + i) % 251 for i in range(len(data))):
            raise RuntimeError(f"invalid resegmented PMTU TCP data: seq_delta={offset} length={len(data)}")
        if offset < 1400 and len(data) > 1:
            saw_resegmented_data = True
        for i, value in enumerate(data):
            reassembled[offset + i] = value
            present[offset + i] = 1
        while contiguous < 1500 and present[contiguous]:
            contiguous += 1
        send(peer_sequence + 1, base_sequence + contiguous, 0x10, timestamp=timestamp)
        timestamp += 1
        if contiguous == 1500:
            break
    if contiguous != 1500 or not saw_resegmented_data:
        raise RuntimeError(f"PMTU TCP transfer ended at {contiguous} of 1500 bytes; "
                           f"resegmented_data={saw_resegmented_data}")
    if reassembled != bytes(i % 251 for i in range(1500)):
        raise RuntimeError("PMTU TCP reassembly differs from the queued application data")
    wait_serial(process, selector, serial, b"AETHER TCP PMTU CLIENT PASS", 10)


def test_http_transport(connection: socket.socket, process: subprocess.Popen[bytes],
                        selector: selectors.BaseSelector, serial: bytearray) -> None:
    local = stable_address("2001:db8:1::")
    peer = ipaddress.IPv6Address("2001:db8:1::1").packed
    link_local = stable_address("fe80::")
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


def run_guest(firmware: str, neighbors: bool = False, udp: bool = False, large: bool = False, dns: bool = False, tcp: bool = False, random_test: bool = False, http: bool = False, dhcp: bool = False, dhcp_info: bool = False, dhcp_dnsmasq: bool = False, dnsmasq_log: Path | None = None, dnsmasq_server: subprocess.Popen[bytes] | None = None, dnsmasq_rebind: bool = False, kea_config: Path | None = None, kea_env: dict[str, str] | None = None, tcp_pmtu: bool = False, dhcp4: bool = False, ipv4_udp: bool = False) -> None:
    (ROOT / "build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="virtio-net-", dir=ROOT / "build") as directory:
        run_guest_in_directory(firmware, Path(directory), neighbors, udp, large, dns, tcp, random_test, http, dhcp, dhcp_info, dhcp_dnsmasq, dnsmasq_log, dnsmasq_server, dnsmasq_rebind, kea_config, kea_env, tcp_pmtu, dhcp4, ipv4_udp)


def run_guest_in_directory(firmware: str, directory: Path, neighbors: bool = False, udp: bool = False, large: bool = False, dns: bool = False, tcp: bool = False, random_test: bool = False, http: bool = False, dhcp: bool = False, dhcp_info: bool = False, dhcp_dnsmasq: bool = False, dnsmasq_log: Path | None = None, dnsmasq_server: subprocess.Popen[bytes] | None = None, dnsmasq_rebind: bool = False, kea_config: Path | None = None, kea_env: dict[str, str] | None = None, tcp_pmtu: bool = False, dhcp4: bool = False, ipv4_udp: bool = False) -> None:
    env = dict(os.environ)
    if not dhcp_dnsmasq:
        env["AETHER_TEST_VIRTIO_NET"] = "1"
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
    if neighbors or udp or random_test or dhcp or dhcp_info or tcp_pmtu or dhcp4 or ipv4_udp:
        init_source = "ipv4_udp_init.c" if ipv4_udp else "dhcp4_init.c" if dhcp4 else "dhcp_init.c" if dhcp else "dhcp_info_init.c" if dhcp_info else "neighbor_init.c"
        client_source = ("ipv4_udp_client.c" if ipv4_udp else "dhcp_client.c" if dhcp else "dhcp_info_client.c" if dhcp_info else "random_client.c" if random_test else
                         "tcp_pmtu_client.c" if tcp_pmtu else
                         "http_client.c" if http else "tcp_client.c" if tcp else
                         "dns_client.c" if dns else "udp_large_client.c" if large else
                         "udp_client.c" if udp else "neighbor_client.c")
        sources = [(init_source, "init.aex")]
        if not dhcp4 or ipv4_udp:
            sources.append((client_source, "neighbor-test.aex"))
        for source, name in sources:
            libraries = []
            if source in ("dns_client.c", "random_client.c"):
                libraries += ["dns.c", "dns_udp.c", "dns_udp4.c", "udp4_socket.c", "dns_tcp.c"]
            if source == "dns_client.c":
                libraries += ["dns_cache.c", "dns_cache_udp.c"]
            if source == "http_client.c":
                libraries += ["http.c", "http_tcp.c"]
            if source == "ipv4_udp_client.c":
                libraries += ["udp4_socket.c", "dns.c", "dns_udp.c", "dns_udp4.c", "dns_tcp.c"]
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
    secret_file = directory / "ipv6-iid.key"
    secret_file.write_bytes(IID_SECRET)
    subprocess.run(["python3", str(ROOT / "tools/afs.py"), "put", str(afs_image),
                    "ipv6-iid.key", str(secret_file)], cwd=ROOT, check=True)
    if neighbors or udp or random_test or dhcp or dhcp_info or dhcp4 or ipv4_udp:
        subprocess.run(["python3", str(ROOT / "tools/afs.py"), "put", str(afs_image),
                        "neighbor", str(directory / "ipv6-control.aex")], cwd=ROOT, check=True)
        if not dhcp4 or ipv4_udp:
            subprocess.run(["python3", str(ROOT / "tools/afs.py"), "put", str(afs_image),
                            "neighbor-test", str(directory / "neighbor-test.aex")], cwd=ROOT, check=True)
    if firmware == "uefi":
        subprocess.run([str(ROOT / "scripts" / "build-uefi.sh")], cwd=ROOT,
                       env=env, check=True)
        image = ROOT / "build" / "AETHER-UEFI.img"
    else:
        subprocess.run([str(ROOT / "scripts" / "build.sh")], cwd=ROOT,
                       env=env, check=True)
    listener: socket.socket | None = None
    port = 0
    if not dhcp_dnsmasq:
        listener = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        port = listener.getsockname()[1]
    command = [QEMU, "-machine", "q35" if firmware == "uefi" else "pc",
        "-cpu", os.environ.get("AETHER_QEMU_CPU", "EPYC-v4" if tcp or tcp_pmtu or dns or random_test or http or dhcp or ipv4_udp else "qemu64"), "-m", "256M"]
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
        "-netdev", ("tap,id=net0,ifname=tap-aether,script=no,downscript=no" if dhcp_dnsmasq else
                    f"socket,id=net0,connect=127.0.0.1:{port}"),
        "-device", f"virtio-net-pci,netdev=net0,{os.environ.get('AETHER_VIRTIO_NET_OPTION', 'disable-modern=on')},mac={MAC.hex(':')}",
        "-display", "none", "-serial", "stdio", "-monitor", "none",
        "-no-reboot", "-no-shutdown",
    ]
    process = subprocess.Popen(command, cwd=ROOT, stdin=subprocess.PIPE,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    kea_process: subprocess.Popen[bytes] | None = None
    kea_log_stream = None
    assert process.stdout is not None and process.stdin is not None
    selector = selectors.DefaultSelector()
    selector.register(process.stdout, selectors.EVENT_READ)
    serial = bytearray()
    connection: socket.socket | None = None
    dhcp_reply_filter = False
    try:
        if kea_config is not None:
            if dnsmasq_log is None or kea_env is None:
                raise RuntimeError("Kea QEMU test is missing its log path or runtime environment")
            wait_serial(process, selector, serial, b"AETHER IPV6 CONTROL READY", 20)
            kea_log_stream = dnsmasq_log.open("wb")
            kea_process = subprocess.Popen([os.environ["AETHER_KEA_DHCP6"], "-X", "-c", str(kea_config)],
                                           cwd=ROOT, env=kea_env, stdout=kea_log_stream,
                                           stderr=subprocess.STDOUT)
            kea_start_deadline = time.monotonic() + 10
            while "DHCP6_STARTED" not in dnsmasq_log.read_text(errors="replace") and time.monotonic() < kea_start_deadline:
                if kea_process.poll() is not None:
                    raise RuntimeError(f"Kea exited before startup:\n{dnsmasq_log.read_text(errors='replace')}")
                time.sleep(0.1)
            if "DHCP6_STARTED" not in dnsmasq_log.read_text(errors="replace"):
                raise RuntimeError(f"Kea did not report startup:\n{dnsmasq_log.read_text(errors='replace')}")
        if listener is not None:
            listener.settimeout(8)
            try:
                connection, _ = listener.accept()
            except TimeoutError as error:
                raise RuntimeError("QEMU did not connect to VirtIO-net socket backend") from error
            connection.settimeout(8)
        if not dhcp_dnsmasq:
            wait_serial(process, selector, serial, b"AETHER VIRTIO NET RX READY", 8)
        if connection is not None:
            outgoing = frame_read(connection, 8)
            if outgoing[:6] != b"\xff" * 6 or outgoing[6:12] != MAC or \
                    outgoing[12:14] != b"\x88\xb5" or b"AETHER-TX" not in outgoing:
                raise RuntimeError(f"unexpected guest Ethernet transmit frame: {outgoing.hex()}")
            frame_write(connection, inbound_ipv4_frame())
            frame_write(connection, inbound_ipv6_frame())
        if not dhcp_dnsmasq:
            wait_serial(process, selector, serial,
                        b"VirtIO network RX/TX integration test: PASS", 8)
        if dhcp_dnsmasq:
            wait_serial(process, selector, serial, b"AETHER IPV6 CONTROL READY", 10)
            raw = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(3))
            try:
                raw.bind(("tap-aether", 0))
                source = ipaddress.IPv6Address("fe80::1").packed
                destination = ipaddress.IPv6Address("ff02::1").packed
                router_advertisement = bytearray(16)
                router_advertisement[0] = 134
                router_advertisement[4] = 64
                router_advertisement[5] = 0x80
                struct.pack_into("!H", router_advertisement, 6, 1800)
                frame = icmpv6_frame(source, destination, bytes.fromhex("020000000001"),
                                     bytes.fromhex("333300000001"), router_advertisement, 255)
                for _ in range(5):
                    raw.send(frame)
                    time.sleep(0.2)
            finally:
                raw.close()
            wait_serial(process, selector, serial, b"AETHER DHCP CLIENT PASS", 20)
            if dnsmasq_rebind:
                subprocess.run(["nft", "add", "table", "ip6", "aether_dhcp_test"], check=True)
                subprocess.run(["nft", "add", "chain", "ip6", "aether_dhcp_test", "output",
                                "{ type filter hook output priority -300; policy accept; }"], check=True)
                dhcp_reply_filter = True
                subprocess.run(["nft", "add", "rule", "ip6", "aether_dhcp_test", "output",
                                "udp", "sport", "547", "udp", "dport", "546", "drop"], check=True)
            if dnsmasq_log is None:
                raise RuntimeError("DHCP server integration has no server log path")
            log_text = dnsmasq_log.read_text(errors="replace")
            if kea_config is not None:
                wait_serial(process, selector, serial, b"AETHER DHCP LEASE REFRESH PASS", 90)
                log_text = dnsmasq_log.read_text(errors="replace")
                if "DHCP6_PACKET_RECEIVED" not in log_text or "2001:db8:1::42" not in log_text:
                    raise RuntimeError(f"Kea did not record DHCPv6 client traffic for the lease:\n{log_text}")
                print(f"DHCPv6 IA_NA, DAD, DNS/search and T1 renewal interoperability with Kea passed under QEMU {firmware.upper()}")
                return
            if "DHCPv6" not in log_text or "2001:db8:1::42" not in log_text:
                raise RuntimeError(f"dnsmasq did not record the assigned DHCPv6 lease:\n{log_text}")
            renew_deadline = time.monotonic() + 75
            while "DHCPRENEW" not in log_text and time.monotonic() < renew_deadline:
                if process.poll() is not None:
                    raise RuntimeError(f"QEMU exited before DHCPv6 renewal (status {process.returncode})")
                for key, _ in selector.select(0.2):
                    chunk = os.read(key.fd, 4096)
                    if chunk:
                        serial.extend(chunk)
                        for failure in (b"AETHER DHCP ADDRESS DUPLICATE", b"AETHER DHCP ADDRESS QUERY FAILED",
                                        b"KERNEL PANIC", b"AETHER IPV6 CONTROL FAILED"):
                            if failure in serial:
                                raise RuntimeError(f"guest failed before DHCPv6 renewal: {failure.decode()}\n{serial.decode(errors='replace')}")
                log_text = dnsmasq_log.read_text(errors="replace")
            if "DHCPRENEW" not in log_text:
                raise RuntimeError(f"dnsmasq did not record a DHCPv6 Renew within 75 seconds:\n{log_text}")
            if not dnsmasq_rebind:
                wait_serial(process, selector, serial, b"AETHER DHCP LEASE REFRESH PASS", 20)
                print(f"DHCPv6 IA_NA, DAD, DNS/search and T1 renewal interoperability with dnsmasq passed under QEMU {firmware.upper()}")
            else:
                if dnsmasq_server is None:
                    raise RuntimeError("DHCPv6 Rebind integration has no dnsmasq process")
                rebind_deadline = time.monotonic() + 75
                while "DHCPREBIND" not in log_text and time.monotonic() < rebind_deadline:
                    if b"AETHER DHCP LEASE REFRESH PASS" in serial:
                        raise RuntimeError("guest lease lifetime refreshed while DHCP replies were dropped")
                    if process.poll() is not None:
                        raise RuntimeError(f"QEMU exited before DHCPv6 Rebind (status {process.returncode})")
                    for key, _ in selector.select(0.2):
                        chunk = os.read(key.fd, 4096)
                        if chunk:
                            serial.extend(chunk)
                            if b"AETHER DHCP LEASE REFRESH PASS" in serial:
                                raise RuntimeError("guest lease lifetime refreshed while DHCP replies were dropped")
                    log_text = dnsmasq_log.read_text(errors="replace")
                if "DHCPREBIND" not in log_text:
                    raise RuntimeError(f"dnsmasq did not record T2 DHCPv6 Rebind:\n{log_text}")
                subprocess.run(["nft", "delete", "table", "ip6", "aether_dhcp_test"], check=True)
                dhcp_reply_filter = False
                rebind_reply_deadline = time.monotonic() + 20
                while "DHCPREPLY" not in log_text and time.monotonic() < rebind_reply_deadline:
                    if process.poll() is not None:
                        raise RuntimeError(f"QEMU exited after DHCPv6 Rebind (status {process.returncode})")
                    for key, _ in selector.select(0.2):
                        chunk = os.read(key.fd, 4096)
                        if chunk:
                            serial.extend(chunk)
                            if b"AETHER DHCP ADDRESS DUPLICATE" in serial or b"KERNEL PANIC" in serial:
                                raise RuntimeError(f"guest failed during DHCPv6 Rebind:\n{serial.decode(errors='replace')}")
                    log_text = dnsmasq_log.read_text(errors="replace")
                if "DHCPREPLY" not in log_text or "2001:db8:1::42" not in log_text:
                    raise RuntimeError(f"dnsmasq did not reply to DHCPv6 Rebind for the active lease:\n{log_text}")
                wait_serial(process, selector, serial, b"AETHER DHCP LEASE REFRESH PASS", 20)
                print(f"DHCPv6 IA_NA, DNS/search and same-server T2 Rebind interoperability passed under QEMU {firmware.upper()}")
            return
        if ipv4_udp:
            assert connection is not None
            check_dad_probe(connection)
            wait_serial(process, selector, serial, b"AETHER IPV6 CONTROL READY", 8)
            test_dhcp4_exchange(connection, process, selector, serial, ipv4_udp=True)
            print(f"DHCPv4, ARP, IPv4 UDP and DNS AAAA round trips passed under QEMU {firmware.upper()}")
            return
        if dhcp4:
            assert connection is not None
            check_dad_probe(connection)
            wait_serial(process, selector, serial, b"AETHER IPV6 CONTROL READY", 8)
            test_dhcp4_exchange(connection, process, selector, serial,
                                t2_rebind=True, acd_conflict=True)
            print(f"DHCPv4 conflict decline/reacquisition, T1 renewal and T2 Rebind passed under QEMU {firmware.upper()}")
            return
        if dhcp or dhcp_info:
            assert connection is not None
            check_dad_probe(connection)
            wait_serial(process, selector, serial, b"AETHER IPV6 CONTROL READY", 8)
            if dhcp_info:
                test_dhcp6_information(connection)
                wait_serial(process, selector, serial, b"AETHER DHCP INFO PASS", 12)
                print(f"DHCPv6 O-flag Information-request and DNS/search configuration passed under QEMU {firmware.upper()}")
            else:
                test_dhcp6_exchange(connection)
                wait_serial(process, selector, serial, b"AETHER DHCP CLIENT PASS", 12)
                test_dhcp6_lease_lifecycle(connection)
                print(f"DHCPv6 DAD, DNS, T1 renewal and T2 rebinding passed under QEMU {firmware.upper()}")
            return
        if random_test:
            check_dad_probe(connection)
            wait_serial(process, selector, serial, b"AETHER RANDOM CLIENT PASS", 10)
            print(f"Random syscall and TCP entropy policy passed under QEMU {firmware.upper()}")
            return
        if udp:
            check_dad_probe(connection)
            wait_serial(process, selector, serial, b"AETHER IPV6 CONTROL READY", 8)
            test_router_discovery(connection, global_echo=False, dns=dns, mtu=1280 if tcp else 1500)
            if tcp_pmtu:
                test_tcp_pmtu_transport(connection, process, selector, serial)
                print(f"ICMPv6 Packet Too Big resegmentation passed under QEMU {firmware.upper()}")
                return
            if http:
                test_http_transport(connection, process, selector, serial)
                print(f"IPv6 HTTP GET, chunked and fixed responses, and rejection passed under QEMU {firmware.upper()}")
                return
            if tcp:
                test_tcp_transport(connection, process, selector, serial)
                wait_serial(process, selector, serial, b"AETHER TCP CLIENT PASS", 10)
                print(f"IPv6 TCP, Limited Transmit, RTO RecoveryPoint, ECN, "
                      f"retransmission and close passed under QEMU {firmware.upper()}")
                return
            if dns:
                test_dns_transport(connection, process, selector, serial)
                wait_serial(process, selector, serial, b"AETHER DNS CLIENT PASS", 10)
                print(f"IPv6 DNS discovery, search, failover and AAAA resolution passed under QEMU {firmware.upper()}")
                return
            test_udp_transport(connection, process, selector, serial, large)
            wait_serial(process, selector, serial, b"AETHER UDP LARGE CLIENT PASS" if large else b"AETHER UDP CLIENT PASS", 10)
            print(f"IPv6 UDP bind, route, out-of-order fragment reassembly, receive and checksum rejection passed under QEMU {firmware.upper()}")
            return
        if neighbors:
            check_dad_probe(connection)
            wait_serial(process, selector, serial, b"AETHER IPV6 CONTROL READY", 8)
            test_router_discovery(connection, global_echo=False)
            print("Router discovery and stable SLAAC DAD passed", flush=True)
            test_neighbor_resolution(connection)
            print("Neighbor cache and resolution frames passed", flush=True)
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
        original_local = check_dad_probe(connection)
        peer = ipaddress.IPv6Address("fe80::1").packed
        all_nodes = ipaddress.IPv6Address("ff02::1").packed
        advertisement = bytes((136, 0, 0, 0, 0x20, 0, 0, 0)) + original_local
        frame_write(connection, icmpv6_frame(peer, all_nodes, bytes.fromhex("020000000001"),
                                             bytes.fromhex("333300000001"), advertisement, 255))
        local = check_dad_probe(connection, stable_address("fe80::", 1))
        wait_serial(process, selector, serial, b"AETHER IPV6 IID READY", 8)
        wait_serial(process, selector, serial, b"AETHER IPV6 CONTROL READY", 5)
        test_router_discovery(connection, local=local)
        test_ipv6_control(connection, local)
        print(f"VirtIO-net kernel and Ring-3 TX/RX, IPv6 control replies and rejection passed under QEMU {firmware.upper()}")
    except (OSError, RuntimeError) as error:
        for key, _ in selector.select(0):
            serial.extend(os.read(key.fd, 65536))
        raise RuntimeError(f"{error}; guest serial:\n{serial.decode(errors='replace')}") from error
    finally:
        if connection is not None:
            connection.close()
        if listener is not None:
            listener.close()
        if dhcp_reply_filter:
            subprocess.run(["nft", "delete", "table", "ip6", "aether_dhcp_test"],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        if kea_process is not None and kea_process.poll() is None:
            kea_process.terminate()
            try:
                kea_process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                kea_process.kill()
                kea_process.wait()
        if kea_log_stream is not None:
            kea_log_stream.close()
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()
        selector.close()


def run_dhcp_dnsmasq_namespace(firmwares: tuple[str, ...], rebind_test: bool = False) -> None:
    if os.environ.get("AETHER_DHCP6_IN_NETNS") != "1":
        qemu = os.environ.get("AETHER_QEMU") or shutil.which("qemu-system-x86_64")
        if not qemu:
            local_qemu = Path("/home/ruji/Datos/Applications/qemu-fedora45/bin/qemu-system-x86_64")
            qemu = str(local_qemu) if local_qemu.is_file() else "qemu-system-x86_64"
        qemu_root = Path(qemu).resolve().parents[1] if Path(qemu).is_absolute() else None
        ovmf = qemu_root / "root/usr/share/edk2/ovmf" if qemu_root else None
        ovmf_code = os.environ.get("AETHER_OVMF_CODE") or (str(ovmf / "OVMF_CODE.fd") if ovmf else "")
        ovmf_vars = os.environ.get("AETHER_OVMF_VARS") or (str(ovmf / "OVMF_VARS.fd") if ovmf else "")
        forwarded = ["unshare", "-Urn", "--", "env", "AETHER_DHCP6_IN_NETNS=1", f"AETHER_QEMU={qemu}"]
        if ovmf_code:
            forwarded.append(f"AETHER_OVMF_CODE={ovmf_code}")
        if ovmf_vars:
            forwarded.append(f"AETHER_OVMF_VARS={ovmf_vars}")
        forwarded.extend([sys.executable,
                        str(Path(__file__).resolve()), "--dhcp-server", "dnsmasq-rebind" if rebind_test else "dnsmasq",
                        "--firmware", "both" if len(firmwares) == 2 else firmwares[0]])
        subprocess.run(forwarded, cwd=ROOT, check=True)
        return
    for command in (("ip", "link", "set", "lo", "up"),
                    ("ip", "tuntap", "add", "dev", "tap-aether", "mode", "tap"),
                    ("ip", "link", "set", "tap-aether", "up"),
                    ("ip", "-6", "addr", "add", "fe80::1/64", "dev", "tap-aether"),
                    ("ip", "-6", "addr", "add", "2001:db8:1::1/64", "dev", "tap-aether")):
        subprocess.run(command, check=True, stdout=subprocess.DEVNULL)
    with tempfile.TemporaryDirectory(prefix="aether-dhcp6-dnsmasq-", dir=ROOT / "build") as temporary:
        directory = Path(temporary)
        def server_profile(name: str, uid: str) -> tuple[Path, Path]:
            log = directory / f"{name}.log"
            config = directory / f"{name}.conf"
            address = "2001:db8:1::42"
            config.write_text("\n".join((
                "port=0", "no-resolv", "no-hosts", "bind-interfaces", "interface=tap-aether",
                "user=root", "group=", f"dhcp-duid=32473,{uid}",
                f"dhcp-range={address},{address},64,2m",
                "dhcp-option=option6:dns-server,[2001:4860::53]",
                "dhcp-option=option6:domain-search,lan.test",
                f"dhcp-leasefile={directory / (name + '.leases')}",
                f"pid-file={directory / (name + '.pid')}", "log-dhcp", f"log-facility={log}", "")))
            return config, log

        for firmware in firmwares:
            primary_config, primary_log = server_profile("primary", "01:01")
            subprocess.run(["dnsmasq", "--test", f"--conf-file={primary_config}"], check=True)
            server = subprocess.Popen(["dnsmasq", "--keep-in-foreground", f"--conf-file={primary_config}"],
                                      cwd=ROOT, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            try:
                time.sleep(0.2)
                if server.poll() is not None:
                    error = server.stderr.read().decode(errors="replace") if server.stderr else ""
                    raise RuntimeError(f"primary dnsmasq exited before QEMU started (status {server.returncode}): {error}\n{primary_log.read_text(errors='replace')}")
                run_guest(firmware, udp=True, dhcp=True, dhcp_dnsmasq=True, dnsmasq_log=primary_log,
                          dnsmasq_server=server, dnsmasq_rebind=rebind_test)
            except (OSError, RuntimeError) as error:
                raise RuntimeError(f"{error}\ndnsmasq log:\n{primary_log.read_text(errors='replace')}") from error
            finally:
                if server.poll() is None:
                    server.terminate()
                    server.wait(timeout=3)



def run_dhcp_kea_namespace(firmwares: tuple[str, ...]) -> None:
    if os.environ.get("AETHER_DHCP6_IN_NETNS") != "1":
        kea = os.environ.get("AETHER_KEA_DHCP6") or shutil.which("kea-dhcp6")
        if not kea or not Path(kea).is_file():
            raise RuntimeError("set AETHER_KEA_DHCP6 to an isolated Kea DHCPv6 binary")
        kea_path = Path(kea).resolve()
        kea_libdir = os.environ.get("AETHER_KEA_LIBDIR") or str(kea_path.parent.parent / "lib64")
        kea_lfc = os.environ.get("AETHER_KEA_LFC") or shutil.which("kea-lfc") or str(kea_path.parent / "kea-lfc")
        qemu = os.environ.get("AETHER_QEMU") or shutil.which("qemu-system-x86_64")
        if not qemu:
            local_qemu = Path("/home/ruji/Datos/Applications/qemu-fedora45/bin/qemu-system-x86_64")
            qemu = str(local_qemu) if local_qemu.is_file() else "qemu-system-x86_64"
        qemu_root = Path(qemu).resolve().parents[1] if Path(qemu).is_absolute() else None
        ovmf = qemu_root / "root/usr/share/edk2/ovmf" if qemu_root else None
        ovmf_code = os.environ.get("AETHER_OVMF_CODE") or (str(ovmf / "OVMF_CODE.fd") if ovmf else "")
        ovmf_vars = os.environ.get("AETHER_OVMF_VARS") or (str(ovmf / "OVMF_VARS.fd") if ovmf else "")
        forwarded = ["unshare", "-Urn", "--", "env", "AETHER_DHCP6_IN_NETNS=1",
                     f"AETHER_QEMU={qemu}", f"AETHER_KEA_DHCP6={kea}",
                     f"AETHER_KEA_LIBDIR={kea_libdir}", f"AETHER_KEA_LFC={kea_lfc}"]
        if ovmf_code:
            forwarded.append(f"AETHER_OVMF_CODE={ovmf_code}")
        if ovmf_vars:
            forwarded.append(f"AETHER_OVMF_VARS={ovmf_vars}")
        forwarded.extend([sys.executable, str(Path(__file__).resolve()), "--dhcp-server", "kea",
                          "--firmware", "both" if len(firmwares) == 2 else firmwares[0]])
        subprocess.run(forwarded, cwd=ROOT, check=True)
        return
    for command in (("ip", "link", "set", "lo", "up"),
                    ("ip", "tuntap", "add", "dev", "tap-aether", "mode", "tap"),
                    ("ip", "link", "set", "tap-aether", "up"),
                    ("ip", "-6", "addr", "add", "fe80::1/64", "dev", "tap-aether", "nodad"),
                    ("ip", "-6", "addr", "add", "2001:db8:1::1/64", "dev", "tap-aether")):
        subprocess.run(command, check=True, stdout=subprocess.DEVNULL)
    kea = os.environ["AETHER_KEA_DHCP6"]
    kea_libdir = os.environ["AETHER_KEA_LIBDIR"]
    kea_lfc = os.environ["AETHER_KEA_LFC"]
    for firmware in firmwares:
        with tempfile.TemporaryDirectory(prefix="aether-dhcp6-kea-", dir=ROOT / "build") as temporary:
            directory = Path(temporary)
            config = directory / "kea-dhcp6.conf"
            log = directory / "kea.log"
            runtime = directory / "run"
            runtime.mkdir()
            lease_file = directory / "leases.csv"
            config.write_text(json.dumps({"Dhcp6": {
                "interfaces-config": {"interfaces": ["tap-aether"]},
                "preferred-lifetime": 120, "valid-lifetime": 120,
                "renew-timer": 60, "rebind-timer": 105,
                "lease-database": {"type": "memfile", "name": str(lease_file), "lfc-interval": 0},
                "subnet6": [{"id": 1, "subnet": "2001:db8:1::/64", "interface": "tap-aether",
                    "pools": [{"pool": "2001:db8:1::42-2001:db8:1::42"}],
                    "option-data": [
                        {"name": "dns-servers", "data": "2001:4860::53"},
                        {"name": "domain-search", "data": "lan.test"}]}],
                "loggers": [{"name": "kea-dhcp6", "severity": "DEBUG", "debuglevel": 99,
                    "output_options": [{"output": "stdout"}]}]},}, indent=2) + "\n")
            env = dict(os.environ)
            env["LD_LIBRARY_PATH"] = kea_libdir + (":" + env["LD_LIBRARY_PATH"] if env.get("LD_LIBRARY_PATH") else "")
            env["KEA_PIDFILE_DIR"] = str(runtime)
            env["KEA_LOCKFILE_DIR"] = str(runtime)
            env["KEA_DHCP_DATA_DIR"] = str(directory)
            env["KEA_LFC_EXECUTABLE"] = kea_lfc
            try:
                run_guest(firmware, udp=True, dhcp=True, dhcp_dnsmasq=True,
                          dnsmasq_log=log, kea_config=config, kea_env=env)
            except (OSError, RuntimeError) as error:
                log_text = log.read_text(errors="replace") if log.exists() else ""
                raise RuntimeError(f"{error}\nKea log:\n{log_text}") from error


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--firmware", choices=("bios", "uefi", "both"), default="bios")
    parser.add_argument("--interface", choices=("legacy", "transitional", "modern"), default="legacy")
    parser.add_argument("--neighbors", action="store_true")
    parser.add_argument("--udp", action="store_true")
    parser.add_argument("--udp-large", action="store_true")
    parser.add_argument("--dns", action="store_true")
    parser.add_argument("--dhcp", action="store_true")
    parser.add_argument("--dhcp-info", action="store_true")
    parser.add_argument("--dhcp4", action="store_true")
    parser.add_argument("--ipv4-udp", action="store_true")
    parser.add_argument("--dhcp-server", choices=("peer", "dnsmasq", "dnsmasq-rebind", "kea"), default="peer")
    parser.add_argument("--tcp", action="store_true")
    parser.add_argument("--tcp-pmtu", action="store_true")
    parser.add_argument("--http", action="store_true")
    parser.add_argument("--random", action="store_true")
    args = parser.parse_args()
    os.environ["AETHER_VIRTIO_NET_OPTION"] = {
        "legacy": "disable-modern=on", "transitional": "disable-legacy=off",
        "modern": "disable-legacy=on",
    }[args.interface]
    firmware_modes = ("bios", "uefi") if args.firmware == "both" else (args.firmware,)
    if args.dhcp_server in ("dnsmasq", "dnsmasq-rebind"):
        run_dhcp_dnsmasq_namespace(firmware_modes, args.dhcp_server == "dnsmasq-rebind")
        return 0
    if args.dhcp_server == "kea":
        run_dhcp_kea_namespace(firmware_modes)
        return 0
    for firmware in firmware_modes:
        run_guest(firmware, args.neighbors, args.udp or args.udp_large or args.dns or args.tcp or args.tcp_pmtu or args.http or args.dhcp or args.dhcp_info,
                  args.udp_large, args.dns, args.tcp, args.random, args.http, args.dhcp, args.dhcp_info,
                  tcp_pmtu=args.tcp_pmtu, dhcp4=args.dhcp4 or args.ipv4_udp,
                  ipv4_udp=args.ipv4_udp)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, RuntimeError, subprocess.CalledProcessError) as error:
        print(f"VirtIO-net QEMU test failed: {error}", file=sys.stderr)
        traceback.print_exc()
        raise SystemExit(1)
