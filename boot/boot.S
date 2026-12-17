/* AetherBoot stage 1: BIOS-compatible disk bootstrap. */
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
    sti
    movb %dl, boot_drive

    /* Read three 64-sector chunks and one 8-sector extension. Each BIOS
       transfer stays below 64 KiB and the complete payload stays in low RAM. */
    movw $0x8000, %si
    movw $64, dap_count
    movw $0, dap_offset
    movw $0x0800, dap_segment
    movl $1, dap_lba
    movw $dap, %si
    movb boot_drive, %dl
    movb $0x42, %ah
    int $0x13
    jc disk_error
    movw $0x1000, dap_segment
    movw $64, dap_count
    movl $65, dap_lba
    movb boot_drive, %dl
    movw $dap, %si
    movb $0x42, %ah
    int $0x13
    jc disk_error
    movw $0x1800, dap_segment
    movw $64, dap_count
    movl $129, dap_lba
    movb boot_drive, %dl
    movw $dap, %si
    movb $0x42, %ah
    int $0x13
    jc disk_error
    movw $0x2000, dap_segment
    movw $8, dap_count
    movl $193, dap_lba
    movb boot_drive, %dl
    movw $dap, %si
    movb $0x42, %ah
    int $0x13
    jc disk_error
    ljmp $0, $0x8000

disk_error:
    movw $error_text, %si
print_error:
    lodsb
    testb %al, %al
    jz halt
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
error_text: .asciz "AetherBoot: stage2 read failed"

.org 510
.word 0xaa55
