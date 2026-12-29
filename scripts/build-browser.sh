#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
OUTPUT="${1:-$ROOT/build/browser.aex}"
mkdir -p -- "$(dirname -- "$OUTPUT")"
TEMP_DIR="$(mktemp -d -- "$(dirname -- "$OUTPUT")/.browser-build-XXXXXX")"
trap 'rm -rf -- "$TEMP_DIR"' EXIT
"$ROOT/scripts/build-aex-c.sh" "$ROOT/userspace/browser.c" "$TEMP_DIR/browser.aex" browser \
    "$ROOT/userspace/html_document.c" "$ROOT/userspace/html_layout.c" "$ROOT/userspace/html_forms.c" \
    "$ROOT/userspace/browser_url.c" "$ROOT/userspace/dns.c" \
    "$ROOT/userspace/dns_udp.c" "$ROOT/userspace/dns_udp4.c" "$ROOT/userspace/udp4_socket.c" \
    "$ROOT/userspace/dns_tcp.c" \
    "$ROOT/userspace/http.c" "$ROOT/userspace/http_tcp.c" "$ROOT/userspace/https_tcp.c" \
    "$ROOT/userspace/sha256.c" "$ROOT/userspace/tls13_keys.c" \
    "$ROOT/userspace/chacha20_poly1305.c" "$ROOT/userspace/tls13_record.c" \
    "$ROOT/userspace/x25519.c" "$ROOT/userspace/tls13_client.c" \
    "$ROOT/userspace/rsa_verify.c" "$ROOT/userspace/x509_verify.c" \
    "$ROOT/userspace/tls_trust_file.c"
mv -f -- "$TEMP_DIR/browser.aex" "$OUTPUT"
