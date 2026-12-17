#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
QEMU="${AETHER_QEMU:-qemu-system-x86_64}"
CPU="${AETHER_QEMU_CPU:-qemu64}"
if [[ "$QEMU" == */* ]]; then
    [[ -x "$QEMU" ]] || { echo "QEMU executable not found: $QEMU" >&2; exit 127; }
elif ! command -v "$QEMU" >/dev/null 2>&1; then
    echo "qemu-system-x86_64 is not installed; set AETHER_QEMU to an executable path." >&2
    exit 127
fi
[[ -f "$ROOT/build/AETHER.img" ]] || "$ROOT/scripts/build.sh"
log="$ROOT/build/qemu-smoke.log"
qemu_args=()
if [[ -n "${AETHER_BIOS:-}" ]]; then
    qemu_args+=( -bios "$AETHER_BIOS" )
fi
set +e
timeout 8s "$QEMU" "${qemu_args[@]}" -machine pc -cpu "$CPU" -m 256M \
    -drive "format=raw,file=$ROOT/build/AETHER.img,if=ide" \
    -display none -serial stdio -monitor none -no-reboot -no-shutdown >"$log" 2>&1
status=$?
set -e
if [[ "$status" -ne 124 && "$status" -ne 0 ]]; then
    cat "$log" >&2
    echo "QEMU exited unexpectedly with status $status" >&2
    exit "$status"
fi
if ! rg -q '^AETHER OS BOOT OK\r?$' "$log"; then
    cat "$log" >&2
    echo "kernel boot marker was not observed; log: $log" >&2
    exit 1
fi
if ! rg -q '^AETHER AFS user session skipped: no supported block device\r?$' "$log"; then
    cat "$log" >&2
    echo "normal BIOS boot did not cleanly report the missing optional AFS device; log: $log" >&2
    exit 1
fi
if ! rg -q '^AETHER PCI inventory devices=[1-9][0-9]* complete\r?$' "$log"; then
    cat "$log" >&2
    echo "BIOS PCI configuration scan returned no devices or exceeded its bound; log: $log" >&2
    exit 1
fi
if ! rg -q '^Physical page allocator self-test: PASS\r?$' "$log" ||
   ! rg -q '^Physical page zeroing self-test: PASS\r?$' "$log" ||
   ! rg -q '^Physical pages free: [1-9][0-9]* \(MiB\): [1-9][0-9]*\r?$' "$log" ||
   ! rg -q '^AETHER memory-map format version: 1 regions: [1-9][0-9]*\r?$' "$log" ||
   ! rg -q '^Virtual memory self-test: PASS\r?$' "$log" ||
   ! rg -q '^Address-space isolation self-test: PASS\r?$' "$log" ||
   ! rg -q '^Kernel NX and region lifecycle self-test: PASS\r?$' "$log" ||
       ! rg -q '^Kernel heap self-test: PASS\r?$' "$log" ||
   ! rg -q '^2D compositor clipping and alpha self-test: PASS\r?$' "$log" ||
   ! rg -q '^Ring 3 NX, isolation, syscall, and stack-guard self-test: PASS\r?$' "$log" ||
   ! rg -q '^Cooperative task switching and isolated IPC self-test: PASS\r?$' "$log" ||
   ! rg -q '^AETHER CPL3 console write: PASS\r?$' "$log"; then
    cat "$log" >&2
    echo "BIOS E820 allocator or kernel-owned virtual-memory map did not pass; log: $log" >&2
    exit 1
fi
printf 'QEMU boot smoke test passed; serial log: %s\n' "$log"

# Corrupt one code byte without updating the image hash; stage 2 must stop before
# jumping to the kernel. Capture its debugcon message as a machine-readable check.
bad_image="$ROOT/build/AETHER-corrupt.img"
debug_log="$ROOT/build/qemu-corrupt-debug.log"
cp "$ROOT/build/AETHER.img" "$bad_image"
python3 - "$bad_image" "$ROOT/build/kernel-layout.txt" "$ROOT/build/kernel-payload-offset.txt" <<'PY'
from pathlib import Path
import sys
image_path = Path(sys.argv[1])
header_offset = int(Path(sys.argv[2]).read_text().split()[0])
payload_offset = int(Path(sys.argv[3]).read_text())
image = bytearray(image_path.read_bytes())
image[512 + payload_offset + header_offset + 56] ^= 1
image_path.write_bytes(image)
PY
: > "$debug_log"
set +e
timeout 12s "$QEMU" "${qemu_args[@]}" -machine pc -cpu "$CPU" -m 256M \
    -drive "format=raw,file=$bad_image,if=ide" \
    -display none -serial stdio -monitor none -debugcon "file:$debug_log" \
    -global isa-debugcon.iobase=0xe9 -no-reboot -no-shutdown >"$ROOT/build/qemu-corrupt-serial.log" 2>&1 &
qemu_pid=$!
set -e
rejected=0
for _ in $(seq 1 120); do
    if rg -q 'AetherBoot: kernel image invalid or damaged' "$debug_log"; then
        rejected=1
        break
    fi
    if ! kill -0 "$qemu_pid" 2>/dev/null; then
        break
    fi
    sleep 0.1
done
if kill -0 "$qemu_pid" 2>/dev/null; then
    kill "$qemu_pid" 2>/dev/null || true
fi
wait "$qemu_pid" 2>/dev/null || true
if [[ "$rejected" -ne 1 ]] || rg -q '^AETHER OS BOOT OK\r?$' "$ROOT/build/qemu-corrupt-serial.log"; then
    cat "$ROOT/build/qemu-corrupt-serial.log" >&2
    cat "$debug_log" >&2
    echo "BIOS stage 2 did not safely reject the damaged kernel image" >&2
    exit 1
fi
printf 'BIOS stage 2 rejected a damaged kernel image as expected\n'
