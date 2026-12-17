/* AetherBoot stage 2: establish long mode and transfer to the embedded kernel. */
#include "failure_codes.h"
.code16
.section .text
.global _start
_start:
    cli
    cld
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es

    /* The header can be anywhere in the embedded kernel. Its segment and
       within-segment offset are supplied by the image builder. */
    movw $KERNEL_HEADER_SEGMENT, %ax
    movw %ax, %es
    cmpl $0x48544541, %es:KERNEL_HEADER_OFFSET
    jne bad_kernel_header
    cmpl $0x4e52454b, %es:(KERNEL_HEADER_OFFSET + 4)
    jne bad_kernel_header
    cmpl $1, %es:(KERNEL_HEADER_OFFSET + 8)
    jne bad_kernel_header
    cmpl $56, %es:(KERNEL_HEADER_OFFSET + 12)
    jne bad_kernel_header
    cmpl $1, %es:(KERNEL_HEADER_OFFSET + 16)
    jne bad_kernel_header
    cmpl $0, %es:(KERNEL_HEADER_OFFSET + 20)
    jne bad_kernel_header
    cmpl $KERNEL_SIZE, %es:(KERNEL_HEADER_OFFSET + 24)
    jne bad_kernel_header
    cmpl $0, %es:(KERNEL_HEADER_OFFSET + 28)
    jne bad_kernel_header
    cmpl $KERNEL_MEMORY_SIZE, %es:(KERNEL_HEADER_OFFSET + 32)
    jne bad_kernel_header
    cmpl $0, %es:(KERNEL_HEADER_OFFSET + 36)
    jne bad_kernel_header
    cmpl $0, %es:(KERNEL_HEADER_OFFSET + 40)
    jne bad_kernel_header
    cmpl $0, %es:(KERNEL_HEADER_OFFSET + 44)
    jne bad_kernel_header
    cmpl $0, %es:(KERNEL_HEADER_OFFSET + 52)
    jne bad_kernel_header

    /* FNV-1a catches accidental payload damage; the hash field is treated as zero. */
    movl $0x811c9dc5, %eax
    movw $KERNEL_PAYLOAD_SEGMENT, %bx
    movw %bx, %es
    xorw %si, %si
    xorl %edi, %edi
    movl $KERNEL_SIZE, %ecx
hash_kernel:
    xorl %edx, %edx
    cmpl $(KERNEL_HEADER_FILE_OFFSET + 48), %edi
    jb hash_kernel_byte
    cmpl $(KERNEL_HEADER_FILE_OFFSET + 52), %edi
    jb hash_kernel_mix
hash_kernel_byte:
    movzbl %es:(%si), %edx
hash_kernel_mix:
    xorl %edx, %eax
    imull $0x01000193, %eax, %eax
    incw %si
    jnz hash_kernel_advance
    movw %es, %bx
    addw $0x1000, %bx
    movw %bx, %es
hash_kernel_advance:
    incl %edi
    decl %ecx
    jnz hash_kernel
    movw $KERNEL_HEADER_SEGMENT, %bx
    movw %bx, %es
    cmpl %es:(KERNEL_HEADER_OFFSET + 48), %eax
    jne bad_kernel_checksum
    call vbe_init

    /* Collect a bounded E820 map in low memory for the kernel. */
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movw $0x5000, %di
    xorl %ebx, %ebx
    xorw %bp, %bp
e820_next:
    cmpw $64, %bp
    jae e820_truncated
    movl $1, %es:20(%di)       /* Default ACPI 3.x attributes: enabled. */
    movl $0xe820, %eax
    movl $0x534d4150, %edx
    movl $24, %ecx
    pushw %bp
    pushw %di
    pushw %es
    sti
    int $0x15
    cli
    popw %es
    popw %di
    popw %bp
    jc e820_done
    cmpl $0x534d4150, %eax
    jne e820_done
    cmpl $20, %ecx
    jb e820_done
    incw %bp
    addw $24, %di
.ifdef AETHER_TEST_E820_TRUNCATED
    /* Test build: emulate a continuation token at the 64-entry boundary. */
    movw $64, %bp
    movl $1, %ebx
.endif
    testl %ebx, %ebx
    jnz e820_next
    jmp e820_done
e820_truncated:
    orw $0x8000, %bp          /* Boot info reports this as an incomplete map. */
e820_done:
    movw %bp, 0x4ff0

    /* Require the CPU features used by this bootstrap. */
    movl $0x80000000, %eax
    cpuid
    cmpl $0x80000001, %eax
    jb unsupported_cpu
    movl $0x80000001, %eax
    cpuid
    btl $29, %edx
    jnc unsupported_cpu
    movl $1, %eax
    cpuid
    btl $6, %edx
    jnc unsupported_cpu
    btl $3, %edx
    jnc unsupported_cpu

    /* Enable A20 through the fast gate. */
    inb $0x92, %al
    orb $2, %al
    outb %al, $0x92

    /* Build identity-mapped 0..1 GiB page tables using 2 MiB pages. */
    movw $0x9000, %ax
    movw %ax, %es
    xorw %di, %di
    xorw %ax, %ax
    movw $3072, %cx
    rep stosw
    movl $0x91003, %es:0x0000
    movl $0x00000000, %es:0x0004
    movl $0x92003, %es:0x1000
    movl $0x00000000, %es:0x1004
    movw $0x9200, %ax
    movw %ax, %es
    xorw %di, %di
    movl $0x00000083, %eax
    movl $0, %edx
    movw $512, %cx
map_loop:
    movl %eax, %es:(%di)
    movl %edx, %es:4(%di)
    addl $0x200000, %eax
    adcl $0, %edx
    addw $8, %di
    loop map_loop

    lgdt gdt_descriptor
    movl %cr4, %eax
    orl $0x20, %eax
    movl %eax, %cr4
    movl $0x90000, %eax
    movl %eax, %cr3
    movl $0xc0000080, %ecx
    rdmsr
    orl $0x100, %eax
    wrmsr
    /* Enter 32-bit protected mode first, then activate paging and long mode. */
    movl %cr0, %eax
    orl $0x00000001, %eax
    movl %eax, %cr0
    ljmpl $0x08, $protected_entry

unsupported_cpu:
    movw $cpu_error_text, %si
    jmp print_error
bad_kernel_header:
    movw $kernel_error_text, %si
    jmp print_error
bad_kernel_checksum:
    movw $checksum_error_text, %si
print_error:
    lodsb
    testb %al, %al
    jz halt
    outb %al, $0xe9
    movb $0x0e, %ah
    int $0x10
    jmp print_error
halt:
    cli
1:  hlt
    jmp 1b

.code32
protected_entry:
    movl %cr0, %eax
    orl $0x80000000, %eax
    movl %eax, %cr0
    ljmpl $0x18, $long_entry

.code64
long_entry:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movq $0x70000, %rsp

    /* Copy the embedded image to its linked address at 1 MiB. */
    movq $KERNEL_PAYLOAD_PHYS, %rsi
    movq $0x100000, %rdi
    movq $((KERNEL_SIZE + 7) / 8), %rcx
    rep movsq
    xorq %rdi, %rdi
    movq $0x100000, %rax
    jmp *%rax

.code16
.align 8
gdt:
    .quad 0
    .quad 0x00cf9a000000ffff /* 32-bit protected-mode code */
    .quad 0x00cf92000000ffff /* data */
    .quad 0x00af9a000000ffff /* 64-bit code */
gdt_end:
gdt_descriptor:
    .word gdt_end - gdt - 1
    .long gdt
kernel_error_text:
    .ascii "AetherBoot: kernel image invalid or damaged\r\nAETHER BOOT ERROR code="
    .asciz AETHER_BOOT_STRINGIFY(AETHER_BOOT_HEADER)
checksum_error_text:
    .ascii "AetherBoot: kernel image invalid or damaged\r\nAETHER BOOT ERROR code="
    .asciz AETHER_BOOT_STRINGIFY(AETHER_BOOT_CHECKSUM)
cpu_error_text:
    .ascii "AetherBoot: CPU lacks long mode, PAE, or 2 MiB pages\r\nAETHER BOOT ERROR code="
    .asciz AETHER_BOOT_STRINGIFY(AETHER_BOOT_CPU)

#include "vbe.inc"
