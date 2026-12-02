#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
QEMU="${AETHER_QEMU:-qemu-system-x86_64}"
BUILD="$ROOT/build/e820-truncation"

if [[ "$QEMU" == */* ]]; then
    [[ -x "$QEMU" ]] || { echo "QEMU executable not found: $QEMU" >&2; exit 127; }
elif ! command -v "$QEMU" >/dev/null 2>&1; then
    echo "qemu-system-x86_64 is not installed; set AETHER_QEMU to an executable path." >&2
    exit 127
fi

AETHER_BUILD_DIR="$BUILD" AETHER_TEST_E820_TRUNCATED=1 "$ROOT/scripts/build.sh"
log="$BUILD/e820-truncation.log"
qemu_args=()
if [[ -n "${AETHER_BIOS:-}" ]]; then
    qemu_args+=( -bios "$AETHER_BIOS" )
fi
set +e
timeout 8s "$QEMU" "${qemu_args[@]}" -machine pc -cpu qemu64 -m 256M \
    -drive "format=raw,file=$BUILD/AETHER.img,if=ide" \
    -display none -serial stdio -monitor none -no-reboot -no-shutdown >"$log" 2>&1
status=$?
set -e
if [[ "$status" -ne 124 && "$status" -ne 0 ]]; then
    cat "$log" >&2
    echo "QEMU exited unexpectedly with status $status" >&2
    exit "$status"
fi
if ! rg -q '^AETHER OS BOOT OK\r?$' "$log" ||
   ! rg -q '^BIOS E820 map incomplete or malformed; allocator disabled\r?$' "$log" ||
   rg -q '^Physical page allocator self-test: PASS\r?$' "$log" ||
   rg -q '^Virtual memory self-test: PASS\r?$' "$log"; then
    cat "$log" >&2
    echo "incomplete BIOS E820 map was not safely rejected; log: $log" >&2
    exit 1
fi
printf 'BIOS E820 truncation path passed; serial log: %s\n' "$log"
