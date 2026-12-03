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
image="$ROOT/build/afs-mount-$suffix.raw"
corrupt="$ROOT/build/afs-mount-$suffix-corrupt.raw"
payload="$ROOT/build/afs-payload-$suffix.bin"
executable="$ROOT/build/aex-smoke-$suffix.aex"
broken_executable="$ROOT/build/aex-broken-$suffix.aex"
python3 "$ROOT/tools/afs.py" format "$image" --size-mib 1
python3 - "$payload" <<'PY'
from pathlib import Path
import sys
Path(sys.argv[1]).write_bytes(bytes((i * 17 + 3) & 0xff for i in range(9000)))
PY
python3 "$ROOT/tools/afs.py" put "$image" payload.bin "$payload"
as --64 -o "$ROOT/build/aex-smoke.o" "$ROOT/tests/aex_smoke.S"
objcopy -O binary --only-section=.text "$ROOT/build/aex-smoke.o" "$ROOT/build/aex-smoke.bin"
objcopy -O binary --only-section=.data "$ROOT/build/aex-smoke.o" "$ROOT/build/aex-smoke.data"
python3 "$ROOT/tools/aex.py" pack "$executable" --code "$ROOT/build/aex-smoke.bin" \
    --data "$ROOT/build/aex-smoke.data" --bss-size 8 --stack-pages 2
python3 "$ROOT/tools/afs.py" put "$image" smoke.aex "$executable"
python3 - "$executable" "$broken_executable" <<'PY'
from pathlib import Path
import sys
source, target = map(Path, sys.argv[1:])
image = bytearray(source.read_bytes())
image[64] ^= 1
target.write_bytes(image)
PY
python3 "$ROOT/tools/afs.py" put "$image" broken.aex "$broken_executable"

run_qemu() {
    local marker="$1" logfile="$2" status
    set +e
    timeout 10s "$QEMU" -machine pc -cpu qemu64 -m 256M \
        -drive "format=raw,file=$ROOT/build/AETHER.img,if=ide" \
        -drive "if=none,id=afs0,format=raw,file=$3" \
        -device virtio-blk-pci,drive=afs0,disable-modern=on \
        -display none -serial stdio -monitor none -no-reboot -no-shutdown >"$logfile" 2>&1
    status=$?
    set -e
    if [[ "$status" -ne 124 && "$status" -ne 0 ]]; then
        cat "$logfile" >&2
        echo "QEMU exited unexpectedly with status $status" >&2
        return "$status"
    fi
    if ! rg -q "^$marker\\r?$" "$logfile"; then
        cat "$logfile" >&2
        echo "Expected AFS marker was not observed: $marker" >&2
        return 1
    fi
}

AETHER_TEST_AFS_MOUNT=1 "$ROOT/scripts/build.sh"
run_qemu "AFS v1 read-only mount: PASS" "$ROOT/build/afs-mount.log" "$image"
rg -q '^AFS file lookup/read self-test: PASS\r?$' "$ROOT/build/afs-mount.log"
rg -q '^AEX AFS ring-3 load/exit self-test: PASS\r?$' "$ROOT/build/afs-mount.log"
rg -q '^AEX damaged-image rejection: PASS\r?$' "$ROOT/build/afs-mount.log"
python3 - "$image" "$corrupt" <<'PY'
from pathlib import Path
import sys
source, target = map(Path, sys.argv[1:])
data = bytearray(source.read_bytes())
data[64] ^= 0x40
target.write_bytes(data)
PY
AETHER_TEST_AFS_MOUNT=2 "$ROOT/scripts/build.sh"
run_qemu "AFS corrupt-image rejection: PASS" "$ROOT/build/afs-corrupt-mount.log" "$corrupt"
printf 'AFS QEMU read-only mount and corrupt-image rejection passed\n'
