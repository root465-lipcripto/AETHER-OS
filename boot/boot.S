/* AetherBoot stage 1: BIOS-compatible disk bootstrap. */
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
    movw %ax, %ss
    movw $0x7c00, %sp
    movl $0, 0x4fe0           /* No GPT boot identity on the raw BIOS path. */
    sti
    movb %dl, boot_drive

    /* Each EDD request is 32 KiB and cannot cross a 64 KiB boundary.
       The builder bounds the complete payload below the stage-2 stack. */
.if PAYLOAD_SECTORS < 64 || PAYLOAD_SECTORS > 512 || (PAYLOAD_SECTORS % 64)
.error "payload must be a multiple of 64 sectors, at most 512"
.endif
    movw $0, dap_offset
    movw $0x0800, dap_segment
    movl $1, dap_lba
    movw $(PAYLOAD_SECTORS / 64), remaining_chunks
read_chunk:
    movw $64, dap_count
    movw $dap, %si
    movb boot_drive, %dl
    movb $0x42, %ah
    pushw %ds
    int $0x13
    popw %ds
    jc disk_error
    addw $0x0800, dap_segment
    addl $64, dap_lba
    decw remaining_chunks
    jnz read_chunk
    ljmp $0, $0x8000

disk_error:
    movw $error_text, %si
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

.align 4
dap:
    .byte 0x10, 0
 dap_count: .word 1
 dap_offset: .word 0
 dap_segment: .word 0
 dap_lba: .quad 0
boot_drive: .byte 0
remaining_chunks: .word 0
error_text:
    .ascii "AetherBoot: stage2 read failed\r\nAETHER BOOT ERROR code="
    .asciz AETHER_BOOT_STRINGIFY(AETHER_BOOT_DISK)

.org 510
.word 0xaa55
