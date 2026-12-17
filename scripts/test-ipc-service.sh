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
image="$ROOT/build/ipc-service-$suffix.raw"
program_dir="$ROOT/build/ipc-service-$suffix"
mkdir -p "$program_dir"
python3 "$ROOT/tools/afs.py" format "$image" --size-mib 1
for program in init service-server service-client; do
    as --64 -o "$program_dir/$program.o" \
        "$ROOT/tests/aex-ipc-$program.S"
    objcopy -O binary --only-section=.text "$program_dir/$program.o" \
        "$program_dir/$program.bin"
    objcopy -O binary --only-section=.data "$program_dir/$program.o" \
        "$program_dir/$program.data"
    python3 "$ROOT/tools/aex.py" pack "$program_dir/$program.aex" \
        --code "$program_dir/$program.bin" --data "$program_dir/$program.data" \
        --bss-size 0 --stack-pages 2
done
python3 "$ROOT/tools/afs.py" put "$image" init.aex "$program_dir/init.aex"
python3 "$ROOT/tools/afs.py" put "$image" service "$program_dir/service-server.aex"
python3 "$ROOT/tools/afs.py" put "$image" client "$program_dir/service-client.aex"

"$ROOT/scripts/build.sh"
log="$ROOT/build/ipc-service-qemu.log"
set +e
timeout 15s "$QEMU" -machine pc -cpu "${AETHER_QEMU_CPU:-qemu64}" -m 256M \
    -drive "format=raw,file=$ROOT/build/AETHER.img,if=ide" \
    -drive "if=none,id=afs0,format=raw,file=$image" \
    -device virtio-blk-pci,drive=afs0,disable-modern=on \
    -display none -serial stdio -monitor none -no-reboot -no-shutdown >"$log" 2>&1
status=$?
set -e
if [[ "$status" -ne 124 && "$status" -ne 0 ]]; then
    cat "$log" >&2
    echo "QEMU exited unexpectedly with status $status" >&2
    exit "$status"
fi
for marker in \
    "AETHER AFS user session started" \
    "AETHER IPC SERVICE CHANNEL TEST PASSED" \
    "AETHER AFS user session ended"; do
    if ! rg -q "^$marker\\r?$" "$log"; then
        cat "$log" >&2
        echo "Expected IPC service marker was not observed: $marker" >&2
        exit 1
    fi
done
python3 - "$log" <<'PY'
import re
import sys

with open(sys.argv[1], encoding="utf-8", errors="replace") as log:
    counts = re.findall(r"AETHER IPC blocking receives=(\d+) wakes=(\d+)", log.read())
if not counts or not any(int(receives) >= 2 and receives == wakes for receives, wakes in counts):
    raise SystemExit("Expected at least two completed blocking IPC receives")
PY
printf 'AEX sibling service request/reply passed under BIOS QEMU; serial log: %s\n' "$log"
