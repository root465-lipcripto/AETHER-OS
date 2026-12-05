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
spawner_executable="$ROOT/build/aex-spawner-$suffix.aex"
child_executable="$ROOT/build/aex-child-$suffix.aex"
fs_executable="$ROOT/build/aex-fs-$suffix.aex"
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
as --64 -o "$ROOT/build/aex-spawn.o" "$ROOT/tests/aex_spawn.S"
objcopy -O binary --only-section=.text "$ROOT/build/aex-spawn.o" "$ROOT/build/aex-spawn.bin"
objcopy -O binary --only-section=.data "$ROOT/build/aex-spawn.o" "$ROOT/build/aex-spawn.data"
python3 "$ROOT/tools/aex.py" pack "$spawner_executable" --code "$ROOT/build/aex-spawn.bin" \
    --data "$ROOT/build/aex-spawn.data" --bss-size 0 --stack-pages 2
as --64 -o "$ROOT/build/aex-child.o" "$ROOT/tests/aex_child.S"
objcopy -O binary --only-section=.text "$ROOT/build/aex-child.o" "$ROOT/build/aex-child.bin"
objcopy -O binary --only-section=.data "$ROOT/build/aex-child.o" "$ROOT/build/aex-child.data"
python3 "$ROOT/tools/aex.py" pack "$child_executable" --code "$ROOT/build/aex-child.bin" \
    --data "$ROOT/build/aex-child.data" --bss-size 0 --stack-pages 2
as --64 -o "$ROOT/build/aex-fs.o" "$ROOT/tests/aex_fs.S"
objcopy -O binary --only-section=.text "$ROOT/build/aex-fs.o" "$ROOT/build/aex-fs.bin"
objcopy -O binary --only-section=.data "$ROOT/build/aex-fs.o" "$ROOT/build/aex-fs.data"
python3 "$ROOT/tools/aex.py" pack "$fs_executable" --code "$ROOT/build/aex-fs.bin" \
    --data "$ROOT/build/aex-fs.data" --bss-size 0 --stack-pages 2
python3 "$ROOT/tools/afs.py" put "$image" smoke.aex "$executable"
python3 "$ROOT/tools/afs.py" put "$image" spawn.aex "$spawner_executable"
python3 "$ROOT/tools/afs.py" put "$image" child.aex "$child_executable"
python3 "$ROOT/tools/afs.py" put "$image" fs.aex "$fs_executable"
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
run_qemu "AFS v1 mount and journal recovery: PASS" "$ROOT/build/afs-mount.log" "$image"
rg -q '^AFS file lookup/read self-test: PASS\r?$' "$ROOT/build/afs-mount.log"
rg -q '^AEX AFS ring-3 load/exit self-test: PASS\r?$' "$ROOT/build/afs-mount.log"
rg -q '^AEX task-create syscall, quota, and child cleanup: PASS\r?$' "$ROOT/build/afs-mount.log"
rg -q '^AEX ring-3 AFS scoped-capability syscalls: PASS\r?$' "$ROOT/build/afs-mount.log"
rg -q '^AEX damaged-image rejection: PASS\r?$' "$ROOT/build/afs-mount.log"
rg -q '^AFS journal file write/read self-test: PASS\r?$' "$ROOT/build/afs-mount.log"
run_qemu "AFS v1 mount and journal recovery: PASS" "$ROOT/build/afs-remount.log" "$image"
rg -q '^AFS journal file write/read self-test: PASS\r?$' "$ROOT/build/afs-remount.log"
python3 "$ROOT/tools/afs.py" check "$image"
python3 - "$image" <<'PY'
from pathlib import Path
import struct
import sys
image = Path(sys.argv[1]).read_bytes()
total = struct.unpack_from("<Q", image, 16)[0]
bitmap_blocks = struct.unpack_from("<Q", image, 32)[0]
inode_start = struct.unpack_from("<Q", image, 40)[0]
inode_count = struct.unpack_from("<Q", image, 72)[0]
root = struct.unpack_from("<Q", image, 88)[0]
directory = image[root * 4096:(root + 1) * 4096]
count = struct.unpack_from("<I", directory, 8)[0]
def read_root_file(name):
    target_id = None
    for index in range(2, count):
        off = 64 + index * 64
        length = directory[off + 5]
        if directory[off + 8:off + 8 + length] == name:
            target_id = struct.unpack_from("<I", directory, off)[0]
            break
    assert target_id is not None, name
    inode_off = inode_start * 4096 + (target_id - 1) * 128
    size = struct.unpack_from("<Q", image, inode_off + 32)[0]
    extent = struct.unpack_from("<Q", image, inode_off + 48)[0]
    return image[extent * 4096:extent * 4096 + size]

assert read_root_file(b"written.txt") == b"AFS journal write survived reboot\0"
assert read_root_file(b"ring3.txt") == b"A" * 5000
assert read_root_file(b"childout") == b"scoped"
assert struct.unpack_from("<Q", image, 16)[0] == total
assert bitmap_blocks >= 1 and inode_count >= count
print("AFS kernel-created file persisted and passed host validation")
PY

# Simulate power loss after a redo record is prepared but before home metadata is written.
recovery="$ROOT/build/afs-recovery-$suffix.raw"
cp "$image" "$recovery"
python3 - "$recovery" <<'PY'
from pathlib import Path
import sys
sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from tools.afs import BLOCK_SIZE, JOURNAL_HEADER_CRC_OFFSET, make_journal_header
path = Path(sys.argv[1])
data = bytearray(path.read_bytes())
journal = int.from_bytes(data[112:120], "little")
headers = [data[(journal + i) * BLOCK_SIZE:(journal + i + 1) * BLOCK_SIZE]
           for i in range(2)]
sequence = max(int.from_bytes(h[16:24], "little") for h in headers) + 1
slot = sequence & 1
payload = bytes(data[BLOCK_SIZE:2 * BLOCK_SIZE])
header = make_journal_header(sequence, 1, [(1, payload)])
data[(journal + 2) * BLOCK_SIZE:(journal + 3) * BLOCK_SIZE] = payload
data[(journal + slot) * BLOCK_SIZE:(journal + slot + 1) * BLOCK_SIZE] = header
path.write_bytes(data)
PY
run_qemu "AFS v1 mount and journal recovery: PASS" "$ROOT/build/afs-recovery.log" "$recovery"
python3 "$ROOT/tools/afs.py" check "$recovery"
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
printf 'AFS QEMU mount, journal recovery, file writes, and corrupt-image rejection passed\n'
