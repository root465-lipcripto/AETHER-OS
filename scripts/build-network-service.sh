#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
OUTPUT="${1:-$ROOT/build/ipv6-control.aex}"
mkdir -p -- "$(dirname -- "$OUTPUT")"
TEMP_DIR="$(mktemp -d -- "$(dirname -- "$OUTPUT")/.network-build-XXXXXX")"
trap 'rm -rf -- "$TEMP_DIR"' EXIT
AETHER_AEX_STACK_PAGES=8 "$ROOT/scripts/build-aex-c.sh" \
    "$ROOT/userspace/ipv6_control_service.c" "$TEMP_DIR/ipv6-control.aex" ipv6-control \
    "$ROOT/kernel/net_packet.c" "$ROOT/kernel/ipv6_packet.c" "$ROOT/kernel/ipv6_control.c" \
    "$ROOT/kernel/ipv6_neighbor.c" "$ROOT/kernel/ipv6_router.c" "$ROOT/kernel/ipv6_slaac.c" \
    "$ROOT/kernel/ipv4_arp.c" "$ROOT/kernel/ipv4_udp.c" \
    "$ROOT/userspace/ipv4_acd.c" "$ROOT/kernel/ipv4_neighbor.c" \
    "$ROOT/kernel/ipv4_route.c" "$ROOT/userspace/ipv4_udp_endpoint.c" \
    "$ROOT/userspace/dhcp4.c" "$ROOT/userspace/dhcp6.c" "$ROOT/userspace/ipv6_reassembly.c" \
    "$ROOT/userspace/slaac_iid.c" "$ROOT/userspace/sha256.c" \
    "$ROOT/kernel/ipv6_route.c" "$ROOT/kernel/ipv6_udp.c" "$ROOT/kernel/ipv6_tcp.c" \
    "$ROOT/userspace/udp_endpoint.c" "$ROOT/userspace/tcp_stream.c" "$ROOT/userspace/tcp_service.c" \
    "$ROOT/userspace/siphash.c"
mv -f -- "$TEMP_DIR/ipv6-control.aex" "$OUTPUT"
