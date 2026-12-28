#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ $# -lt 3 ]]; then
    echo "usage: $0 SOURCE.c OUTPUT.aex IMAGE_NAME [LIBRARY.c ...]" >&2
    exit 2
fi
source_file="$1"
output_file="$2"
image_name="$3"
shift 3
build_dir="$(dirname -- "$output_file")"
mkdir -p "$build_dir"
stem="$build_dir/$(basename -- "$output_file" .aex)"

compile_flags=(-m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fno-builtin \
    -fno-pic -fno-pie -fno-stack-protector -fno-asynchronous-unwind-tables \
    -fno-unwind-tables -fno-ident -mno-red-zone -msse2 -mno-avx -ftls-model=local-exec -mcmodel=large -nostdlib \
    -I "$ROOT/userspace/include" -I "$ROOT/userspace" -I "$ROOT/kernel" -Wa,-I,"$ROOT")
gcc "${compile_flags[@]}" -c "$source_file" -o "$stem.o"
library_objects=()
for library in "$@"; do
    object="$stem-lib-${#library_objects[@]}.o"
    gcc "${compile_flags[@]}" -c "$library" -o "$object"
    library_objects+=("$object")
done
gcc "${compile_flags[@]}" -c "$ROOT/userspace/tls.c" -o "$stem-tls.o"
as --64 -o "$stem-crt0.o" "$ROOT/userspace/crt0.S"
ld -m elf_x86_64 -nostdlib --no-undefined --build-id=none \
    -T "$ROOT/userspace/aex.ld" -o "$stem.elf" "$stem-crt0.o" "$stem.o" "$stem-tls.o" "${library_objects[@]}"
objcopy -O binary --only-section=.text "$stem.elf" "$stem.code"
objcopy -O binary --only-section=.data --only-section=.tdata "$stem.elf" "$stem.data"
bss_size="$(python3 - "$stem.elf" "$stem.data" <<'PY'
import os
import subprocess
import sys

symbols = {}
for line in subprocess.check_output(["nm", "-n", sys.argv[1]], text=True).splitlines():
    fields = line.split()
    if len(fields) == 3 and fields[2] in {"__aex_bss_start", "__aex_bss_end"}:
        symbols[fields[2]] = int(fields[0], 16)
if len(symbols) != 2:
    raise SystemExit("could not find AEX BSS boundary symbols")
size = symbols["__aex_bss_end"] - (0x100050000 + os.path.getsize(sys.argv[2]))
if size < 0:
    raise SystemExit("AEX BSS symbols are out of order")
print(size)
PY
)"
stack_pages="${AETHER_AEX_STACK_PAGES:-2}"
python3 "$ROOT/tools/aex.py" pack "$output_file" --code "$stem.code" \
    --data "$stem.data" --bss-size "$bss_size" --stack-pages "$stack_pages"
python3 "$ROOT/tools/aex.py" check "$output_file"
printf 'Built AEX %s (%s)\n' "$image_name" "$output_file"
