#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="$ROOT/build/exception-test"
QEMU="${AETHER_QEMU:-qemu-system-x86_64}"
CODE="${AETHER_OVMF_CODE:-/usr/share/edk2/ovmf/OVMF_CODE.fd}"
VARS="${AETHER_OVMF_VARS:-/usr/share/edk2/ovmf/OVMF_VARS.fd}"

if [[ "$QEMU" == */* ]]; then
    [[ -x "$QEMU" ]] || { echo "QEMU executable not found: $QEMU" >&2; exit 127; }
elif ! command -v "$QEMU" >/dev/null 2>&1; then
    echo "qemu-system-x86_64 is not installed; set AETHER_QEMU to an executable path." >&2
    exit 127
fi
for f in "$CODE" "$VARS"; do
    [[ -f "$f" ]] || { echo "OVMF firmware file not found: $f" >&2; exit 127; }
done

mkdir -p "$BUILD"
run_until_exception() {
    local name="$1" expected_vector="$2" expected_cr2="${3:-}"; shift 3
    local log="$BUILD/$name.log"
    set +e
    timeout 10s "$QEMU" "$@" -display none -serial stdio -monitor none \
        -no-reboot -no-shutdown >"$log" 2>&1 &
    local pid=$!
    set -e
    local observed=0
    for _ in $(seq 1 100); do
        if rg -q "^AETHER EXCEPTION vector=$expected_vector error=[0-9]+ rip=0x[0-9a-f]+" "$log"; then
            observed=1
            break
        fi
        if ! kill -0 "$pid" 2>/dev/null; then break; fi
        sleep 0.1
    done
    if kill -0 "$pid" 2>/dev/null; then kill "$pid" 2>/dev/null || true; fi
    wait "$pid" 2>/dev/null || true
    if [[ "$observed" -ne 1 ]]; then
        cat "$log" >&2
        echo "$name did not report exception vector $expected_vector; log: $log" >&2
        return 1
    fi
    if [[ "$name" == double-fault-* ]] && ! rg -q '^DOUBLE FAULT IST=ok' "$log"; then
        cat "$log" >&2
        echo "$name reached vector 8 without using the dedicated IST stack; log: $log" >&2
        return 1
    fi
    if [[ -n "$expected_cr2" ]] && ! rg -q "^CR2=$expected_cr2" "$log"; then
        cat "$log" >&2
        echo "$name did not report CR2=$expected_cr2; log: $log" >&2
        return 1
    fi
    printf '%s exception-path test passed; serial log: %s\n' "$name" "$log"
}

bios_args=( -machine pc -cpu qemu64 -m 256M )
if [[ -n "${AETHER_BIOS:-}" ]]; then bios_args+=( -bios "$AETHER_BIOS" ); fi
run_bios_case() {
    local case_name="$1" mode="$2" vector="$3" expected_cr2="${4:-}"
    local case_dir="$BUILD/$case_name/bios"
    AETHER_BUILD_DIR="$case_dir" AETHER_TEST_EXCEPTION="$mode" "$ROOT/scripts/build.sh"
    run_until_exception "$case_name-BIOS" "$vector" "$expected_cr2" "${bios_args[@]}" \
        -drive "format=raw,file=$case_dir/AETHER.img,if=ide"
}

run_uefi_case() {
    local case_name="$1" mode="$2" vector="$3" expected_cr2="${4:-}"
    local case_dir="$BUILD/$case_name/uefi"
    AETHER_BUILD_DIR="$case_dir" AETHER_TEST_EXCEPTION="$mode" "$ROOT/scripts/build-uefi.sh"
    cp "$VARS" "$BUILD/OVMF_VARS.$case_name.fd"
    run_until_exception "$case_name-UEFI" "$vector" "$expected_cr2" -machine q35 -cpu qemu64 -m 256M \
        -drive "if=pflash,unit=0,format=raw,readonly=on,file=$CODE" \
        -drive "if=pflash,unit=1,format=raw,file=$BUILD/OVMF_VARS.$case_name.fd" \
        -drive "format=raw,file=$case_dir/AETHER-UEFI.img,if=ide"
}

run_bios_case invalid-opcode 1 6
run_uefi_case invalid-opcode 1 6
run_bios_case divide-error 2 0
run_uefi_case divide-error 2 0
run_bios_case page-fault 3 14 0x0000008000000000
run_bios_case readonly-page-fault 5 14 0x000000003f000000
run_uefi_case readonly-page-fault 5 14 0x000000003f000000
run_uefi_case page-fault 3 14 0x0000008000000000
run_bios_case double-fault 4 8
run_uefi_case double-fault 4 8
