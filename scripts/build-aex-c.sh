#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ $# -ne 3 ]]; then
    echo "usage: $0 SOURCE.c OUTPUT.aex IMAGE_NAME" >&2
    exit 2
fi
source_file="$1"
output_file="$2"
image_name="$3"
build_dir="$(dirname -- "$output_file")"
mkdir -p "$build_dir"
stem="$build_dir/$(basename -- "$output_file" .aex)"

gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fno-builtin \
    -fno-pic -fno-pie -fno-stack-protector -fno-asynchronous-unwind-tables \
    -fno-unwind-tables -fno-ident -mno-red-zone -mcmodel=large -nostdlib \
    -I "$ROOT/userspace" -c "$source_file" -o "$stem.o"
as --64 -o "$stem-crt0.o" "$ROOT/userspace/crt0.S"
ld -m elf_x86_64 -nostdlib --no-undefined --build-id=none \
    -T "$ROOT/userspace/aex.ld" -o "$stem.elf" "$stem-crt0.o" "$stem.o"
objcopy -O binary --only-section=.text "$stem.elf" "$stem.code"
objcopy -O binary --only-section=.data "$stem.elf" "$stem.data"
bss_size="$(python3 - "$stem.elf" <<'PY'
import subprocess
import sys

symbols = {}
for line in subprocess.check_output(["nm", "-n", sys.argv[1]], text=True).splitlines():
    fields = line.split()
    if len(fields) == 3 and fields[2] in {"__aex_bss_start", "__aex_bss_end"}:
        symbols[fields[2]] = int(fields[0], 16)
if len(symbols) != 2:
    raise SystemExit("could not find AEX BSS boundary symbols")
size = symbols["__aex_bss_end"] - symbols["__aex_bss_start"]
if size < 0:
    raise SystemExit("AEX BSS symbols are out of order")
print(size)
PY
)"
python3 "$ROOT/tools/aex.py" pack "$output_file" --code "$stem.code" \
    --data "$stem.data" --bss-size "$bss_size" --stack-pages 2
python3 "$ROOT/tools/aex.py" check "$output_file"
printf 'Built AEX %s (%s)\n' "$image_name" "$output_file"
