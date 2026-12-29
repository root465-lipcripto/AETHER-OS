#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${AETHER_BUILD_DIR:-$ROOT/build}"
"$ROOT/scripts/build.sh"
for tool in gcc as objcopy ld nm mkfs.fat mmd mcopy; do
    command -v "$tool" >/dev/null 2>&1 || { echo "missing required UEFI build tool: $tool" >&2; exit 1; }
done

read -r kernel_header_offset expected_kernel_file_size kernel_mem_size \
    < "$BUILD/kernel-layout.txt"
if (( kernel_mem_size > 16 * 1024 * 1024 )); then
    echo "kernel memory span exceeds the loader limit" >&2
    exit 1
fi
kernel_file_size=$(stat -c %s "$BUILD/kernel.bin")
if (( kernel_file_size != expected_kernel_file_size )); then
    echo "kernel image size differs from the sealed image header" >&2
    exit 1
fi
if (( kernel_file_size > kernel_mem_size )); then
    echo "kernel file is larger than its linked memory span" >&2
    exit 1
fi

# Build a PE32+ EFI application using GCC/binutils, without a foreign runtime.
secure_flags=()
test_flags=()
if [[ -n "${AETHER_UEFI_TEST_INJECT:-}" ]]; then
    if [[ ! "$AETHER_UEFI_TEST_INJECT" =~ ^[1-6]$ ]]; then
        echo "AETHER_UEFI_TEST_INJECT must be between 1 and 6" >&2
        exit 1
    fi
    if [[ -n "${AETHER_BOOT_PUBLIC_KEY:-}" ]]; then
        echo "UEFI fault injection cannot be combined with a provisioned secure-boot key" >&2
        exit 1
    fi
    test_flags=(-DAETHER_UEFI_TEST_INJECT="$AETHER_UEFI_TEST_INJECT" -fno-tree-vectorize
        -fno-jump-tables -fno-merge-constants)
fi
if [[ -n "${AETHER_BOOT_PUBLIC_KEY:-}" ]]; then
    python3 "$ROOT/scripts/boot-key-header.py" "$AETHER_BOOT_PUBLIC_KEY" "$BUILD/boot-key.h"
    secure_flags=(-DAETHER_SECURE_BOOT=1 -fno-tree-vectorize -fno-jump-tables
        -fno-merge-constants -include "$BUILD/boot-key.h")
fi
gcc -m64 -std=c11 -O2 -Wall -Wextra -Werror -ffreestanding -fno-builtin \
    -fpie -fno-stack-protector -fno-asynchronous-unwind-tables \
    -fno-unwind-tables -fshort-wchar -fno-ident -mno-red-zone \
    -DAETHER_KERNEL_MEMORY_SIZE="${kernel_mem_size}u" \
    -DAETHER_KERNEL_HEADER_OFFSET="${kernel_header_offset}u" \
    "${secure_flags[@]}" "${test_flags[@]}" -I "$ROOT/uefi" -I "$ROOT/kernel" -c "$ROOT/uefi/boot.c" -o "$BUILD/uefi-boot.o"
if [[ -n "${AETHER_BOOT_PUBLIC_KEY:-}" || -n "${AETHER_UEFI_TEST_INJECT:-}" ]]; then
    python3 "$ROOT/scripts/elf-to-efi-coff.py" "$BUILD/uefi-boot.o" "$BUILD/uefi-boot.obj"
else
objcopy -O pe-x86-64 "$BUILD/uefi-boot.o" "$BUILD/uefi-boot.obj"
# GNU objcopy maps ELF x86-64 PC32 relocations to COFF ADDR32 and loses
# section-relative addends. Translate the relocations to COFF REL32 and restore
# addends for local .data/.rodata references before linking the EFI application.
python3 - "$BUILD/uefi-boot.o" "$BUILD/uefi-boot.obj" <<'PY'
import re, struct, subprocess, sys
from pathlib import Path
elf, pe = map(Path, sys.argv[1:])
b = bytearray(pe.read_bytes())
sections = struct.unpack_from("<H", b, 2)[0]
section_numbers = {}
coff_relocations = []
for i in range(sections):
    sh = 20 + i * 40
    name = bytes(b[sh:sh + 8]).split(b"\0", 1)[0].decode()
    section_numbers[name] = i + 1
    _raw_size, raw_ptr, reloc_ptr = struct.unpack_from("<III", b, sh + 16)
    reloc_count = struct.unpack_from("<H", b, sh + 32)[0]
    if name == ".text":
        for j in range(reloc_count):
            coff_relocations.append((reloc_ptr + j * 10, raw_ptr))
elf_relocations = []
for line in subprocess.check_output(["objdump", "-r", str(elf)], text=True).splitlines():
    match = re.match(r"\s*([0-9a-f]+)\s+R_X86_64_PC32\s+(\S+)", line)
    if match:
        elf_relocations.append((int(match.group(1), 16), match.group(2)))
if len(elf_relocations) != len(coff_relocations):
    raise SystemExit("ELF and COFF relocation counts differ")
symbol_table = struct.unpack_from("<I", b, 8)[0]
symbol_count = struct.unpack_from("<I", b, 12)[0]
string_table = symbol_table + symbol_count * 18
section_symbols = {}
for section in (".data", ".rodata"):
    if section not in section_numbers:
        continue
    symbol_index = symbol_count
    name = ("AETHDAT" if section == ".data" else "AETHROD").encode().ljust(8, b"\0")
    b[string_table:string_table] = name + struct.pack("<IhHBB", 0, section_numbers[section], 0, 2, 0)
    symbol_count += 1
    string_table += 18
    section_symbols[section] = symbol_index
struct.pack_into("<I", b, 12, symbol_count)
for (offset, target), (relocation, raw_ptr) in zip(elf_relocations, coff_relocations):
    coff_offset, _symbol, kind = struct.unpack_from("<IIH", b, relocation)
    if coff_offset != offset or kind != 0x0002:
        raise SystemExit(f"unexpected COFF relocation order/type: ELF={offset:#x}, COFF={coff_offset:#x}, type={kind:#x}")
    struct.pack_into("<H", b, relocation + 8, 0x0004)
    matched_section = False
    for section in section_symbols:
        if target.startswith(section):
            symbol_index = section_symbols[section]
            addend_match = re.search(r"([+-])0x([0-9a-f]+)", target)
            elf_addend = 0
            if addend_match:
                elf_addend = int(addend_match.group(2), 16)
                if addend_match.group(1) == "-":
                    elf_addend = -elf_addend
            addend = elf_addend + 4
            struct.pack_into("<I", b, relocation + 4, symbol_index)
            struct.pack_into("<i", b, raw_ptr + offset, addend)
            matched_section = True
            break
    if target.startswith(".") and not target.startswith(".LC") and not matched_section:
        raise SystemExit(f"unsupported ELF relocation target: {target}")
else:
    pe.write_bytes(b)
    print(f"Translated {len(elf_relocations)} ELF PC32 relocations to COFF REL32")
PY
fi
cat > "$BUILD/kernel_blob.S" <<EOF_ASM
.section .rodata,"a",@progbits
.balign 16
.global aether_kernel_start
aether_kernel_start:
.incbin "$BUILD/kernel.bin"
.global aether_kernel_end
aether_kernel_end:
EOF_ASM
as --64 -o "$BUILD/kernel_blob.o" "$BUILD/kernel_blob.S"
objcopy -O pe-x86-64 "$BUILD/kernel_blob.o" "$BUILD/kernel_blob.obj"
ld -mi386pep --dynamicbase --enable-reloc-section --image-base 0x1000000 --subsystem 10 --entry efi_main -o "$BUILD/BOOTX64.EFI" \
    "$BUILD/uefi-boot.obj" "$BUILD/kernel_blob.obj"

# Create a FAT32 EFI System Partition image with a separate kernel file.
ESP="$BUILD/AETHER-UEFI.img"
truncate -s 64M "$ESP"
mkfs.fat -F 32 -n AETHER "$ESP" >/dev/null
mmd -i "$ESP" ::/EFI ::/EFI/BOOT ::/AETHER
mcopy -i "$ESP" "$BUILD/BOOTX64.EFI" ::/EFI/BOOT/BOOTX64.EFI
mcopy -i "$ESP" "$BUILD/kernel.bin" ::/AETHER/KERNEL.BIN
mcopy -i "$ESP" "$BUILD/kernel.elf" ::/AETHER/KERNEL.ELF

# Verify the PE application and the exact filesystem payloads before booting.
objdump -p "$BUILD/BOOTX64.EFI" > "$BUILD/uefi-pe-header.txt"
rg -q 'Subsystem[[:space:]]+0000000a[[:space:]]+\(EFI application\)' "$BUILD/uefi-pe-header.txt"
mkdir -p "$BUILD/verify-fat"
mcopy -i "$ESP" ::/AETHER/KERNEL.BIN "$BUILD/verify-fat/kernel.bin"
cmp "$BUILD/kernel.bin" "$BUILD/verify-fat/kernel.bin"
printf 'Built UEFI image %s (%s bytes); PE32+ application, separate kernel file (%s bytes, %s-byte memory span)\n' \
    "$ESP" "$(stat -c %s "$ESP")" "$kernel_file_size" "$kernel_mem_size"
