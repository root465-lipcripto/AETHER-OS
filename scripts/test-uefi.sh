#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
QEMU="${AETHER_QEMU:-qemu-system-x86_64}"
CPU="${AETHER_QEMU_CPU:-qemu64}"
CODE="${AETHER_OVMF_CODE:-/usr/share/edk2/ovmf/OVMF_CODE.fd}"
VARS="${AETHER_OVMF_VARS:-/usr/share/edk2/ovmf/OVMF_VARS.fd}"
for f in "$CODE" "$VARS"; do
    [[ -f "$f" ]] || { echo "OVMF firmware file not found: $f" >&2; exit 127; }
done
if [[ "$QEMU" == */* ]]; then
    [[ -x "$QEMU" ]] || { echo "QEMU executable not found: $QEMU" >&2; exit 127; }
elif ! command -v "$QEMU" >/dev/null 2>&1; then
    echo "qemu-system-x86_64 is not installed; set AETHER_QEMU to its path." >&2
    exit 127
fi
[[ -f "$ROOT/build/AETHER-UEFI.img" ]] || "$ROOT/scripts/build-uefi.sh"
cp "$VARS" "$ROOT/build/OVMF_VARS.test.fd"
log="$ROOT/build/uefi-qemu-smoke.log"
debug="$ROOT/build/uefi-debug.log"
: > "$debug"
set +e
timeout 20s "$QEMU" -machine q35 -cpu "$CPU" -m 256M \
    -drive "if=pflash,unit=0,format=raw,readonly=on,file=$CODE" \
    -drive "if=pflash,unit=1,format=raw,file=$ROOT/build/OVMF_VARS.test.fd" \
    -drive "format=raw,file=$ROOT/build/AETHER-UEFI.img,if=ide" \
    -display none -serial stdio -monitor none -debugcon "file:$debug" -global isa-debugcon.iobase=0xe9 -no-reboot -no-shutdown >"$log" 2>&1
status=$?
set -e
if [[ "$status" -ne 124 && "$status" -ne 0 ]]; then
    cat "$log" >&2
    cat "$debug" >&2
    echo "UEFI QEMU exited unexpectedly with status $status" >&2
    exit "$status"
fi
if ! rg -q '^AETHER OS BOOT OK\r?$' "$log"; then
    cat "$log" >&2
    cat "$debug" >&2
    echo "UEFI kernel boot marker was not observed; log: $log" >&2
    exit 1
fi
if ! rg -q '^AETHER PCI inventory devices=[1-9][0-9]* complete\r?$' "$log"; then
    cat "$log" >&2
    cat "$debug" >&2
    echo "UEFI PCI configuration scan returned no devices or exceeded its bound; log: $log" >&2
    exit 1
fi
if ! rg -q '^Firmware: UEFI\r?$' "$log"; then
    cat "$log" >&2
    echo "kernel did not validate the UEFI boot-info structure; log: $log" >&2
    exit 1
fi
if ! rg -q '^AETHER GOP framebuffer handoff: PASS [1-9][0-9]{2,}x[1-9][0-9]{2,} stride=[1-9][0-9]* (RGBX8|BGRX8)\r?$' "$log"; then
    cat "$log" >&2
    echo "UEFI GOP framebuffer was not validated and used by the kernel; log: $log" >&2
    exit 1
fi
if ! rg -q '^AETHER AFS user session skipped: no supported block device\r?$' "$log"; then
    cat "$log" >&2
    echo "UEFI boot did not report the missing optional AFS device; log: $log" >&2
    exit 1
fi
if ! rg -q '^Physical pages managed: [1-9][0-9]*\r?$' "$log" ||
   ! rg -q '^Physical pages free: [1-9][0-9]* \(MiB\): [1-9][0-9]*\r?$' "$log" ||
   ! rg -q '^AETHER memory-map format version: 1 regions: [1-9][0-9]*\r?$' "$log" ||
   ! rg -q '^Physical page allocator self-test: PASS\r?$' "$log" ||
   ! rg -q '^Physical page zeroing self-test: PASS\r?$' "$log" ||
   ! rg -q '^Virtual memory self-test: PASS\r?$' "$log" ||
   ! rg -q '^Address-space isolation self-test: PASS\r?$' "$log" ||
   ! rg -q '^Kernel NX and region lifecycle self-test: PASS\r?$' "$log" ||
   ! rg -q '^Kernel heap self-test: PASS\r?$' "$log" ||
   ! rg -q '^2D compositor clipping and alpha self-test: PASS\r?$' "$log" ||
   ! rg -q '^Ring 3 NX, isolation, syscall, and stack-guard self-test: PASS\r?$' "$log" ||
   ! rg -q '^Cooperative task switching and isolated IPC self-test: PASS\r?$' "$log" ||
   ! rg -q '^AETHER CPL3 console write: PASS\r?$' "$log"; then
    cat "$log" >&2
    echo "kernel physical or virtual memory initialization did not pass its self-test; log: $log" >&2
    exit 1
fi
printf 'UEFI QEMU smoke test passed; serial log: %s\n' "$log"
python3 "$ROOT/scripts/test-uefi-framebuffer.py"

test_dir="$ROOT/build/uefi-negative"
mkdir -p "$test_dir"
python3 - "$ROOT/build/kernel.bin" "$ROOT/build/kernel-layout.txt" "$test_dir" <<'PY'
from pathlib import Path
import sys
source = Path(sys.argv[1]).read_bytes()
header_offset = int(Path(sys.argv[2]).read_text().split()[0])
directory = Path(sys.argv[3])
(directory / "empty.bin").write_bytes(b"")
(directory / "truncated.bin").write_bytes(source[:24])
damaged = bytearray(source)
damaged[header_offset + 56] ^= 1
(directory / "damaged.bin").write_bytes(damaged)
PY

run_rejection_case() {
    local case_name="$1"
    local payload="$2"
    local disk="$test_dir/$case_name.img"
    local serial_log="$test_dir/$case_name-serial.log"
    local debug_log="$test_dir/$case_name-debug.log"
    cp "$ROOT/build/AETHER-UEFI.img" "$disk"
    mcopy -o -i "$disk" "$payload" ::/AETHER/KERNEL.BIN
    cp "$VARS" "$test_dir/OVMF_VARS.$case_name.fd"
    : > "$debug_log"

    set +e
    timeout 12s "$QEMU" -machine q35 -cpu "$CPU" -m 256M \
        -drive "if=pflash,unit=0,format=raw,readonly=on,file=$CODE" \
        -drive "if=pflash,unit=1,format=raw,file=$test_dir/OVMF_VARS.$case_name.fd" \
        -drive "format=raw,file=$disk,if=ide" \
        -display none -serial stdio -monitor none -debugcon "file:$debug_log" \
        -global isa-debugcon.iobase=0xe9 -no-reboot -no-shutdown >"$serial_log" 2>&1 &
    local qemu_pid=$!
    set -e

    local rejected=0
    for _ in $(seq 1 120); do
        if rg -q 'Kernel image rejected:' "$debug_log"; then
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
    if [[ "$rejected" -ne 1 ]]; then
        cat "$serial_log" >&2
        cat "$debug_log" >&2
        echo "UEFI did not reject the $case_name kernel image; logs: $test_dir" >&2
        return 1
    fi
    printf 'UEFI rejected %s kernel image as expected\n' "$case_name"
}

run_rejection_case empty "$test_dir/empty.bin"
run_rejection_case truncated "$test_dir/truncated.bin"
run_rejection_case damaged "$test_dir/damaged.bin"
