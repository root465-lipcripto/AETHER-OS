#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
QEMU="${AETHER_QEMU:-qemu-system-x86_64}"
if [[ "$QEMU" == */* ]]; then
    [[ -x "$QEMU" ]] || { echo "QEMU executable not found: $QEMU" >&2; exit 127; }
elif ! command -v "$QEMU" >/dev/null 2>&1; then
    echo "qemu-system-x86_64 is not installed; set AETHER_QEMU to an executable path." >&2
    exit 127
fi

suffix="$(python3 -c 'import uuid; print(uuid.uuid4().hex)')"
image="$ROOT/build/preemption-$suffix.raw"
for program in parent child; do
    as --64 -o "$ROOT/build/preempt-$program-$suffix.o" \
        "$ROOT/tests/aex-preempt-$program.S"
    objcopy -O binary --only-section=.text "$ROOT/build/preempt-$program-$suffix.o" \
        "$ROOT/build/preempt-$program-$suffix.bin"
    objcopy -O binary --only-section=.data "$ROOT/build/preempt-$program-$suffix.o" \
        "$ROOT/build/preempt-$program-$suffix.data"
    python3 "$ROOT/tools/aex.py" pack "$ROOT/build/preempt-$program-$suffix.aex" \
        --code "$ROOT/build/preempt-$program-$suffix.bin" \
        --data "$ROOT/build/preempt-$program-$suffix.data" --bss-size 0 --stack-pages 2
done
python3 "$ROOT/tools/afs.py" format "$image" --size-mib 1
python3 "$ROOT/tools/afs.py" put "$image" init.aex "$ROOT/build/preempt-parent-$suffix.aex"
python3 "$ROOT/tools/afs.py" put "$image" burn "$ROOT/build/preempt-child-$suffix.aex"

log="$ROOT/build/preemption-qemu.log"
set +e
timeout 12s "$QEMU" -machine pc -cpu qemu64 -m 256M \
    -drive "format=raw,file=$ROOT/build/AETHER.img,if=ide" \
    -drive "if=none,id=afs0,format=raw,file=$image" \
    -device virtio-blk-pci,drive=afs0,disable-modern=on \
    -display none -serial stdio -monitor none -no-reboot -no-shutdown >"$log" 2>&1
status=$?
set -e
if [[ "$status" -ne 124 && "$status" -ne 0 ]] ||
   ! rg -q '^AETHER AFS user session ended\r?$' "$log" ||
   ! rg -q '^AETHER PARENT WAIT OK\r?$' "$log"; then
    cat "$log" >&2
    echo "preemption session did not finish cleanly" >&2
    exit 1
fi
child_line="$(rg -n '^AETHER CHILD DONE\r?$' "$log" | head -n1 | cut -d: -f1)"
parent_line="$(rg -n '^AETHER PARENT DONE\r?$' "$log" | head -n1 | cut -d: -f1)"
if [[ -z "$child_line" || -z "$parent_line" || "$child_line" -ge "$parent_line" ]]; then
    cat "$log" >&2
    echo "timer did not run the child before the parent finished its CPU-bound work" >&2
    exit 1
fi
printf 'PIT preemption passed: child ran before parent completion; serial log: %s\n' "$log"
