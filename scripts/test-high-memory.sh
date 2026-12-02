#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
QEMU="${AETHER_QEMU:-qemu-system-x86_64}"
RAM="2048M"
CODE="${AETHER_OVMF_CODE:-/usr/share/edk2/ovmf/OVMF_CODE.fd}"
VARS="${AETHER_OVMF_VARS:-/usr/share/edk2/ovmf/OVMF_VARS.fd}"
if [[ "$QEMU" == */* ]]; then
    [[ -x "$QEMU" ]] || { echo "QEMU executable not found: $QEMU" >&2; exit 127; }
elif ! command -v "$QEMU" >/dev/null 2>&1; then
    echo "qemu-system-x86_64 is not installed; set AETHER_QEMU to its path." >&2
    exit 127
fi
for firmware in "${AETHER_BIOS:-}" "$CODE" "$VARS"; do
    [[ -z "$firmware" || -f "$firmware" ]] || {
        echo "Firmware file not found: $firmware" >&2
        exit 127
    }
done

run_case() {
    local mode="$1"
    local log="$ROOT/build/high-memory-$mode.log"
    local args=(-machine pc -cpu qemu64 -m "$RAM")
    if [[ "$mode" == bios ]]; then
        [[ -z "${AETHER_BIOS:-}" ]] || args+=(-bios "$AETHER_BIOS")
        args+=(-drive "format=raw,file=$ROOT/build/AETHER.img,if=ide")
    else
        cp "$VARS" "$ROOT/build/OVMF_VARS.high-memory.fd"
        args=(-machine q35 -cpu qemu64 -m "$RAM"
            -drive "if=pflash,unit=0,format=raw,readonly=on,file=$CODE"
            -drive "if=pflash,unit=1,format=raw,file=$ROOT/build/OVMF_VARS.high-memory.fd"
            -drive "format=raw,file=$ROOT/build/AETHER-UEFI.img,if=ide")
    fi
    local status=0
    timeout 20s "$QEMU" "${args[@]}" -display none -serial stdio -monitor none \
        -no-reboot -no-shutdown >"$log" 2>&1 || status=$?
    if [[ "$status" -ne 124 && "$status" -ne 0 ]]; then
        cat "$log" >&2
        echo "$mode high-memory QEMU exited with status $status" >&2
        return 1
    fi
    if ! rg -q '^AETHER OS BOOT OK\r?$' "$log" ||
       ! rg -q '^Physical pages free above 1 GiB: [1-9][0-9]*\r?$' "$log" ||
       ! rg -q '^Physical page allocator self-test: PASS\r?$' "$log" ||
       ! rg -q '^Physical page zeroing self-test: PASS\r?$' "$log" ||
       ! rg -q '^Virtual memory self-test: PASS\r?$' "$log" ||
       ! rg -q '^Address-space isolation self-test: PASS\r?$' "$log" ||
       ! rg -q '^Kernel NX and region lifecycle self-test: PASS\r?$' "$log" ||
       ! rg -q '^Kernel heap self-test: PASS\r?$' "$log" ||
       ! rg -q '^Ring 3 NX, isolation, syscall, and stack-guard self-test: PASS\r?$' "$log" ||
       ! rg -q '^AETHER CPL3 console write: PASS\r?$' "$log"; then
        cat "$log" >&2
        echo "$mode did not prove allocator and VM coverage above 1 GiB" >&2
        return 1
    fi
    printf '%s 2 GiB high-memory test passed; serial log: %s\n' "$mode" "$log"
}

run_case bios
run_case uefi
