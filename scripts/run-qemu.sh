#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE="$ROOT/build/AETHER.img"
QEMU="${AETHER_QEMU:-qemu-system-x86_64}"
if [[ "$QEMU" == */* ]]; then
    [[ -x "$QEMU" ]] || { echo "QEMU executable not found: $QEMU" >&2; exit 127; }
elif ! command -v "$QEMU" >/dev/null 2>&1; then
    echo "qemu-system-x86_64 is not installed. Build the image with scripts/build.sh first; see docs/DEVELOPMENT.md for emulator setup." >&2
    exit 127
fi
[[ -f "$IMAGE" ]] || "$ROOT/scripts/build.sh"
qemu_args=()
if [[ -n "${AETHER_BIOS:-}" ]]; then
    qemu_args+=( -bios "$AETHER_BIOS" )
fi
storage_args=()
if [[ -n "${AETHER_AFS_IMAGE:-}" ]]; then
    [[ -f "$AETHER_AFS_IMAGE" ]] || {
        echo "AFS image not found: $AETHER_AFS_IMAGE" >&2
        exit 1
    }
    storage_args+=( -drive "if=none,id=afs0,format=raw,file=$AETHER_AFS_IMAGE"
        -device virtio-blk-pci,drive=afs0,disable-modern=on )
fi
exec "$QEMU" "${qemu_args[@]}" -machine pc -cpu qemu64 -m 256M \
    -drive "format=raw,file=$IMAGE,if=ide" "${storage_args[@]}" -no-reboot -no-shutdown
