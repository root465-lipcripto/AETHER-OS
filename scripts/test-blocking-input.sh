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
build="$ROOT/build/blocking-input"
image="$ROOT/build/blocking-input-$suffix.raw"
parent_obj="$ROOT/build/block-parent-$suffix.o"
worker_obj="$ROOT/build/block-worker-$suffix.o"
mkdir -p "$build"

for program in parent worker; do
    if [[ "$program" == parent ]]; then
        source="$ROOT/tests/aex-blocking-input-parent.S"
    else
        source="$ROOT/tests/aex-blocking-input-worker.S"
    fi
    if [[ "$program" == parent ]]; then object="$parent_obj"; else object="$worker_obj"; fi
    as --64 -o "$object" "$source"
    binary="${object%.o}.bin"
    data="${object%.o}.data"
    executable="${object%.o}.aex"
    objcopy -O binary --only-section=.text "$object" "$binary"
    objcopy -O binary --only-section=.data "$object" "$data"
    python3 "$ROOT/tools/aex.py" pack "$executable" --code "$binary" \
        --data "$data" --bss-size 0 --stack-pages 2
done

python3 "$ROOT/tools/afs.py" format "$image" --size-mib 1
python3 "$ROOT/tools/afs.py" put "$image" init.aex "${parent_obj%.o}.aex"
python3 "$ROOT/tools/afs.py" put "$image" worker "${worker_obj%.o}.aex"
AETHER_TEST_INPUT_BLOCK=1 AETHER_BUILD_DIR="$build" "$ROOT/scripts/build.sh"
python3 "$ROOT/scripts/run-blocking-input-qemu.py" "$QEMU" \
    "$build/AETHER.img" "$image" "$ROOT/build/blocking-input-qemu.log"
