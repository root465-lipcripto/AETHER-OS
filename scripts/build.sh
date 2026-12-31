#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${AETHER_BUILD_DIR:-$ROOT/build}"
TEST_EXCEPTION="${AETHER_TEST_EXCEPTION:-0}"
TEST_E820_TRUNCATED="${AETHER_TEST_E820_TRUNCATED:-0}"
TEST_VIRTIO_BLK="${AETHER_TEST_VIRTIO_BLK:-0}"
TEST_HDA="${AETHER_TEST_HDA:-0}"
TEST_VIRTIO_NET="${AETHER_TEST_VIRTIO_NET:-0}"
TEST_AFS_MOUNT="${AETHER_TEST_AFS_MOUNT:-0}"
TEST_INPUT_BLOCK="${AETHER_TEST_INPUT_BLOCK:-0}"
TEST_TLB="${AETHER_TEST_TLB:-0}"
TEST_STORAGE_WAIT="${AETHER_TEST_STORAGE_WAIT:-0}"
TEST_JOURNAL_FAIL="${AETHER_TEST_JOURNAL_FAIL:-0}"
TEST_JOURNAL_HOLD="${AETHER_TEST_JOURNAL_HOLD:-0}"
TEST_NVME_FAULT="${AETHER_TEST_NVME_FAULT:-0}"
TEST_NVME_DELAY="${AETHER_TEST_NVME_DELAY:-0}"
TEST_NVME_NO_MSIX="${AETHER_TEST_NVME_NO_MSIX:-0}"
TEST_BIOS_PADDING="${AETHER_TEST_BIOS_PADDING:-0}"
TEST_BIOS_PADDING_BYTES="${AETHER_TEST_BIOS_PADDING_BYTES:-131072}"
FORCE_PIC="${AETHER_FORCE_PIC:-0}"
PAYLOAD_SECTORS=512
PAYLOAD_BYTES=$((PAYLOAD_SECTORS * 512))
STAGE2_CAPACITY=4096
KERNEL_PAYLOAD_OFFSET=$STAGE2_CAPACITY
KERNEL_CAPACITY=$((PAYLOAD_BYTES - KERNEL_PAYLOAD_OFFSET))
mkdir -p "$BUILD"
if [[ "$FORCE_PIC" != 0 && "$FORCE_PIC" != 1 ]]; then
    echo "AETHER_FORCE_PIC must be 0 or 1" >&2; exit 1
fi

for tool in as ld objcopy; do
    command -v "$tool" >/dev/null 2>&1 || { echo "missing required tool: $tool" >&2; exit 1; }
done
command -v gcc >/dev/null 2>&1 || { echo "missing required tool: gcc" >&2; exit 1; }

gcc -E -P -x assembler-with-cpp "$ROOT/boot/boot.S" -o "$BUILD/boot.s"
as --32 --defsym PAYLOAD_SECTORS="$PAYLOAD_SECTORS" -o "$BUILD/boot.o" "$BUILD/boot.s"
ld -m elf_i386 -T "$ROOT/boot/boot.ld" --oformat binary -o "$BUILD/boot.bin" "$BUILD/boot.o"
boot_size=$(stat -c %s "$BUILD/boot.bin")
if [[ "$boot_size" -ne 512 ]]; then
    echo "stage 1 must be exactly 512 bytes, got $boot_size" >&2
    exit 1
fi

as --64 -o "$BUILD/kernel-entry.o" "$ROOT/kernel/entry.S"
as --64 -o "$BUILD/kernel-ap-trampoline.o" "$ROOT/kernel/ap_trampoline.S"
as --64 -o "$BUILD/kernel-interrupts.o" "$ROOT/kernel/interrupts.S"
as --64 -o "$BUILD/kernel-user-test.o" "$ROOT/kernel/user_test.S"
as --64 -o "$BUILD/kernel-task-test.o" "$ROOT/kernel/task_test.S"
padding_object=()
if [[ "$TEST_BIOS_PADDING" == 1 ]]; then
    if [[ ! "$TEST_BIOS_PADDING_BYTES" =~ ^[1-9][0-9]{0,5}$ ]] ||
       (( TEST_BIOS_PADDING_BYTES < 4096 || TEST_BIOS_PADDING_BYTES > 245760 ||
          TEST_BIOS_PADDING_BYTES % 4096 != 0 )); then
        echo "AETHER_TEST_BIOS_PADDING_BYTES must be a page multiple from 4096 to 245760" >&2
        exit 1
    fi
    as --64 --defsym PADDING_BYTES="$TEST_BIOS_PADDING_BYTES" \
        -o "$BUILD/kernel-bios-padding.o" "$ROOT/tests/bios-kernel-padding.S"
    padding_object+=("$BUILD/kernel-bios-padding.o")
elif [[ "$TEST_BIOS_PADDING" != 0 ]]; then
    echo "AETHER_TEST_BIOS_PADDING must be 0 or 1" >&2; exit 1
fi
if [[ "$TEST_VIRTIO_BLK" != 0 && "$TEST_VIRTIO_BLK" != 1 && "$TEST_VIRTIO_BLK" != 2 && "$TEST_VIRTIO_BLK" != 3 && "$TEST_VIRTIO_BLK" != 4 ]]; then
    echo "AETHER_TEST_VIRTIO_BLK must be 0, 1, 2, 3 or 4" >&2; exit 1
fi
if [[ "$TEST_VIRTIO_NET" != 0 && "$TEST_VIRTIO_NET" != 1 && "$TEST_VIRTIO_NET" != 2 && "$TEST_VIRTIO_NET" != 3 && "$TEST_VIRTIO_NET" != 4 ]]; then
    echo "AETHER_TEST_VIRTIO_NET must be 0, 1, 2, 3 or 4" >&2; exit 1
fi
if [[ "$TEST_AFS_MOUNT" != 0 && "$TEST_AFS_MOUNT" != 1 && "$TEST_AFS_MOUNT" != 2 ]]; then
    echo "AETHER_TEST_AFS_MOUNT must be 0, 1, or 2" >&2; exit 1
fi
if [[ "$TEST_INPUT_BLOCK" != 0 && "$TEST_INPUT_BLOCK" != 1 ]]; then
    echo "AETHER_TEST_INPUT_BLOCK must be 0 or 1" >&2; exit 1
fi
if [[ "$TEST_TLB" != 0 && "$TEST_TLB" != 1 ]]; then
    echo "AETHER_TEST_TLB must be 0 or 1" >&2; exit 1
fi
if [[ "$TEST_STORAGE_WAIT" != 0 && "$TEST_STORAGE_WAIT" != 1 && "$TEST_STORAGE_WAIT" != 2 ]]; then
    echo "AETHER_TEST_STORAGE_WAIT must be 0, 1 or 2" >&2; exit 1
fi
for value in "$TEST_JOURNAL_FAIL" "$TEST_JOURNAL_HOLD"; do
    if [[ ! "$value" =~ ^([0-9]|1[0-2])$ ]]; then
        echo "Journal test phases must be between 0 and 12" >&2; exit 1
    fi
done
if [[ "$TEST_NVME_FAULT" != 0 && "$TEST_NVME_FAULT" != 1 && "$TEST_NVME_FAULT" != 2 ]]; then
    echo "AETHER_TEST_NVME_FAULT must be 0, 1 or 2" >&2; exit 1
fi
if [[ "$TEST_NVME_DELAY" != 0 && "$TEST_NVME_DELAY" != 1 ]]; then
	echo "AETHER_TEST_NVME_DELAY must be 0 or 1" >&2; exit 1
fi
if [[ "$TEST_NVME_NO_MSIX" != 0 && "$TEST_NVME_NO_MSIX" != 1 ]]; then
    echo "AETHER_TEST_NVME_NO_MSIX must be 0 or 1" >&2; exit 1
fi
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -DAETHER_TEST_EXCEPTION="$TEST_EXCEPTION" \
    -DAETHER_TEST_VIRTIO_BLK="$TEST_VIRTIO_BLK" \
    -DAETHER_TEST_VIRTIO_NET="$TEST_VIRTIO_NET" \
    -DAETHER_TEST_AFS_MOUNT="$TEST_AFS_MOUNT" \
    -DAETHER_TEST_INPUT_BLOCK="$TEST_INPUT_BLOCK" \
    -DAETHER_TEST_TLB="$TEST_TLB" \
    -DAETHER_FORCE_PIC="$FORCE_PIC" \
    -nostdlib -DAETHER_TEST_HDA="$TEST_HDA" -c "$ROOT/kernel/kernel.c" \
    -o "$BUILD/kernel.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/memory.c" \
    -o "$BUILD/kernel-memory.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -DAETHER_TEST_TLB="$TEST_TLB" -c "$ROOT/kernel/vm.c" \
    -o "$BUILD/kernel-vm.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/user_memory.c" \
    -o "$BUILD/kernel-user-memory.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/fpu.c" \
    -o "$BUILD/kernel-fpu.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/cpu.c" \
    -o "$BUILD/kernel-cpu.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/tls.c" \
    -o "$BUILD/kernel-tls.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/heap.c" \
    -o "$BUILD/kernel-heap.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/framebuffer.c" \
    -o "$BUILD/kernel-framebuffer.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/compositor.c" \
    -o "$BUILD/kernel-compositor.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/net_packet.c" \
    -o "$BUILD/kernel-net-packet.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/ipv6_packet.c" \
    -o "$BUILD/kernel-ipv6-packet.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -DAETHER_TEST_INPUT_BLOCK="$TEST_INPUT_BLOCK" \
    -nostdlib -c "$ROOT/kernel/task.c" \
    -o "$BUILD/kernel-task.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/random.c" \
    -o "$BUILD/kernel-random.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/aex.c" \
    -o "$BUILD/kernel-aex.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/pci.c" \
    -o "$BUILD/kernel-pci.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/hda.c" \
    -o "$BUILD/kernel-hda.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/virtio_pci.c" \
    -o "$BUILD/kernel-virtio-pci.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/xhci.c" \
    -o "$BUILD/kernel-xhci.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -DAETHER_TEST_VIRTIO_BLK="$TEST_VIRTIO_BLK" \
    -DAETHER_TEST_STORAGE_WAIT="$TEST_STORAGE_WAIT" -DAETHER_TEST_JOURNAL_HOLD="$TEST_JOURNAL_HOLD" -c "$ROOT/kernel/virtio_blk.c" \
    -o "$BUILD/kernel-virtio-blk.o"
for source in block nvme gpt bios_boot; do
    gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
        -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
        -mno-red-zone -mcmodel=small -nostdlib -DAETHER_TEST_NVME_FAULT="$TEST_NVME_FAULT" \
        -DAETHER_TEST_NVME_DELAY="$TEST_NVME_DELAY" \
        -DAETHER_TEST_NVME_NO_MSIX="$TEST_NVME_NO_MSIX" -c "$ROOT/kernel/$source.c" \
        -o "$BUILD/kernel-$source.o"
done
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -DAETHER_TEST_VIRTIO_NET="$TEST_VIRTIO_NET" -c "$ROOT/kernel/virtio_net.c" \
    -o "$BUILD/kernel-virtio-net.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/uart.c" \
    -o "$BUILD/kernel-uart.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/keyboard.c" \
    -o "$BUILD/kernel-keyboard.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -c "$ROOT/kernel/mouse.c" \
    -o "$BUILD/kernel-mouse.o"
gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
    -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
    -mno-red-zone -mcmodel=small -nostdlib -DAETHER_TEST_JOURNAL_FAIL="$TEST_JOURNAL_FAIL" \
    -DAETHER_TEST_JOURNAL_HOLD="$TEST_JOURNAL_HOLD" -c "$ROOT/kernel/afs.c" \
    -o "$BUILD/kernel-afs.o"
for source in acpi acpi_platform lapic ioapic ioapic_platform smp kernel_lock tlb rtc rtc_platform efi_runtime; do
    gcc -m64 -std=c11 -Os -Wall -Wextra -Werror -ffreestanding -fpie -mgeneral-regs-only \
        -fno-stack-protector -fno-asynchronous-unwind-tables -fno-unwind-tables \
        -mno-red-zone -mcmodel=small -nostdlib -DAETHER_TEST_TLB="$TEST_TLB" -c "$ROOT/kernel/$source.c" \
        -o "$BUILD/kernel-$source.o"
done
ld -m elf_x86_64 -nostdlib -T "$ROOT/kernel/linker.ld" \
    -o "$BUILD/kernel.elf" "$BUILD/kernel-entry.o" "$BUILD/kernel-ap-trampoline.o" "$BUILD/kernel-interrupts.o" \
    "$BUILD/kernel-user-test.o" \
    "$BUILD/kernel-task-test.o" \
    "$BUILD/kernel.o" "$BUILD/kernel-memory.o" "$BUILD/kernel-vm.o" "$BUILD/kernel-user-memory.o" "$BUILD/kernel-fpu.o" "$BUILD/kernel-cpu.o" "$BUILD/kernel-tls.o" \
    "$BUILD/kernel-heap.o" "$BUILD/kernel-framebuffer.o" "$BUILD/kernel-compositor.o" \
    "$BUILD/kernel-net-packet.o" "$BUILD/kernel-ipv6-packet.o" \
    "$BUILD/kernel-task.o" "$BUILD/kernel-random.o" "$BUILD/kernel-rtc.o" "$BUILD/kernel-rtc_platform.o" "$BUILD/kernel-aex.o" "$BUILD/kernel-pci.o" "$BUILD/kernel-hda.o" \
    "$BUILD/kernel-virtio-pci.o" "$BUILD/kernel-xhci.o" "$BUILD/kernel-virtio-blk.o" "$BUILD/kernel-virtio-net.o" "$BUILD/kernel-block.o" "$BUILD/kernel-nvme.o" "$BUILD/kernel-gpt.o" "$BUILD/kernel-bios_boot.o" \
    "$BUILD/kernel-uart.o" "$BUILD/kernel-keyboard.o" \
    "$BUILD/kernel-mouse.o" "$BUILD/kernel-afs.o" "$BUILD/kernel-acpi.o" "$BUILD/kernel-acpi_platform.o" \
    "$BUILD/kernel-lapic.o" "$BUILD/kernel-smp.o" "$BUILD/kernel-kernel_lock.o" "$BUILD/kernel-tlb.o" "$BUILD/kernel-ioapic.o" "$BUILD/kernel-ioapic_platform.o" "$BUILD/kernel-efi_runtime.o" "${padding_object[@]}"
objcopy -O binary "$BUILD/kernel.elf" "$BUILD/kernel.bin"
python3 "$ROOT/scripts/finalize-kernel-image.py" "$BUILD/kernel.elf" "$BUILD/kernel.bin" \
    > "$BUILD/kernel-layout.txt"
read -r kernel_header_offset kernel_size kernel_memory_size kernel_entry_offset \
    < "$BUILD/kernel-layout.txt"
kernel_size=$(stat -c %s "$BUILD/kernel.bin")
if [[ "$kernel_size" -eq 0 || "$kernel_size" -gt "$KERNEL_CAPACITY" ]]; then
    echo "BIOS payload reserves $KERNEL_CAPACITY bytes for the kernel; got $kernel_size bytes" >&2
    exit 1
fi

stage2_test_symbols=()
if [[ "$TEST_E820_TRUNCATED" == 1 ]]; then
    stage2_test_symbols+=(--defsym AETHER_TEST_E820_TRUNCATED=1)
fi
gcc -E -P -x assembler-with-cpp "$ROOT/boot/stage2.S" -o "$BUILD/stage2.s"
as --32 "${stage2_test_symbols[@]}" --defsym KERNEL_SIZE="$kernel_size" \
    --defsym KERNEL_PAYLOAD_PHYS="$((0x8000 + KERNEL_PAYLOAD_OFFSET))" \
    --defsym KERNEL_PAYLOAD_SEGMENT="$((0x800 + KERNEL_PAYLOAD_OFFSET / 16))" \
    --defsym KERNEL_HEADER_SEGMENT="$((0x800 + KERNEL_PAYLOAD_OFFSET / 16 + kernel_header_offset / 16))" \
    --defsym KERNEL_HEADER_OFFSET="$((kernel_header_offset % 16))" \
    --defsym KERNEL_HEADER_FILE_OFFSET="$kernel_header_offset" \
    --defsym KERNEL_MEMORY_SIZE="$kernel_memory_size" \
    -o "$BUILD/stage2.o" "$BUILD/stage2.s"
ld -m elf_i386 -T "$ROOT/boot/stage2.ld" --oformat binary -o "$BUILD/stage2.raw" "$BUILD/stage2.o"
stage2_size=$(stat -c %s "$BUILD/stage2.raw")
if [[ "$stage2_size" -gt "$STAGE2_CAPACITY" ]]; then
    echo "stage 2 code exceeds its reserved $STAGE2_CAPACITY bytes ($stage2_size bytes)" >&2
    exit 1
fi

# The GPT MBR and its bootstrap are also built for system-disk images.
as --32 -o "$BUILD/gpt-boot.o" "$ROOT/boot/gpt_boot.S"
ld -m elf_i386 -T "$ROOT/boot/gpt_boot.ld" --oformat binary -o "$BUILD/gpt-boot.bin" "$BUILD/gpt-boot.o"
as --32 -o "$BUILD/gpt-stage.o" "$ROOT/boot/gpt_stage.S"
ld -m elf_i386 -T "$ROOT/boot/gpt_stage.ld" --oformat binary -o "$BUILD/gpt-stage.bin" "$BUILD/gpt-stage.o"
if (( $(stat -c %s "$BUILD/gpt-stage.bin") > 4096 )); then
    echo "GPT bootstrap exceeds its 4096-byte load window" >&2; exit 1
fi

# Stage 1 reads the payload in bounded 64-sector transfers.
# Stage 2 reserves 8 sectors and the remainder carries the kernel image.
truncate -s "$PAYLOAD_BYTES" "$BUILD/stage2.bin"
dd if="$BUILD/stage2.raw" of="$BUILD/stage2.bin" conv=notrunc status=none
dd if="$BUILD/kernel.bin" of="$BUILD/stage2.bin" bs=1 seek="$KERNEL_PAYLOAD_OFFSET" conv=notrunc status=none
printf '%s\n' "$KERNEL_PAYLOAD_OFFSET" > "$BUILD/kernel-payload-offset.txt"
image="$BUILD/AETHER.img"
cat "$BUILD/boot.bin" "$BUILD/stage2.bin" > "$image"

python3 - "$image" "$BUILD/kernel.bin" "$BUILD/kernel-payload-offset.txt" "$PAYLOAD_SECTORS" <<'PY'
from pathlib import Path
import sys
image = Path(sys.argv[1]).read_bytes()
kernel = Path(sys.argv[2]).read_bytes()
offset = int(Path(sys.argv[3]).read_text())
assert len(image) == (1 + int(sys.argv[4])) * 512, "unexpected image length"
assert image[510:512] == b"\x55\xaa", "missing BIOS boot signature"
assert image[512:512 + offset].rstrip(b"\0") != b"", "stage 2 is empty"
assert image[512 + offset:512 + offset + len(kernel)] == kernel, "embedded kernel payload mismatch"
print(f"Image layout OK: 1 boot sector + {sys.argv[4]} payload sectors (stage 2 + embedded kernel)")
PY

printf 'Built %s (%s bytes; kernel %s bytes)\n' "$image" "$(stat -c %s "$image")" "$kernel_size"
