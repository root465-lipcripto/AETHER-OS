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
image="$ROOT/build/virtio-blk-test.raw"
log="$ROOT/build/virtio-blk-test.log"
interface="disable-modern=on"
if [[ "${AETHER_VIRTIO_BLK_MODERN:-0}" == 1 ]]; then
    interface="disable-legacy=on"
    log="$ROOT/build/virtio-blk-modern-test.log"
fi
python3 - "$image" <<'PY'
from pathlib import Path
import sys
image = bytearray(1024 * 1024)
image[7 * 512:8 * 512] = bytes((i ^ 0xa5) & 0xff for i in range(512))
Path(sys.argv[1]).write_bytes(image)
PY
AETHER_TEST_VIRTIO_BLK=1 "$ROOT/scripts/build.sh"
set +e
timeout 12s "$QEMU" -machine pc -cpu qemu64 -m 256M \
    -drive "format=raw,file=$ROOT/build/AETHER.img,if=ide" \
    -drive "if=none,id=blk0,format=raw,file=$image" \
    -device "virtio-blk-pci,drive=blk0,$interface" \
    -display none -serial stdio -monitor none -no-reboot -no-shutdown >"$log" 2>&1
status=$?
set -e
if [[ "$status" -ne 124 && "$status" -ne 0 ]]; then
    cat "$log" >&2
    echo "QEMU exited unexpectedly with status $status" >&2
    exit "$status"
fi
if ! rg -q '^VirtIO block sector read/write self-test: PASS\r?$' "$log"; then
    cat "$log" >&2
    echo "VirtIO block read/write marker missing; log: $log" >&2
    exit 1
fi
python3 - "$image" <<'PY'
from pathlib import Path
import sys
image = Path(sys.argv[1]).read_bytes()
expected = bytes((i * 3 + (i // 512) * 29 + 7) & 0xff for i in range(32 * 512))
assert image[64 * 512:96 * 512] == expected, "32-sector write did not persist"
print("VirtIO block 32-sector host-side persistence check passed")
PY
printf 'VirtIO block QEMU test passed; serial log: %s\n' "$log"
