/* BIOS entry in the protective MBR. The image builder patches boot_lba. */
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
    movb %dl, drive
    movb $0x41, %ah
    movw $0x55aa, %bx
    int $0x13
    jc failed
    cmpw $0xaa55, %bx
    jne failed
    testw $1, %cx
    jz failed
    xorw %ax, %ax
    movw %ax, %ds
    movl boot_lba, %eax
    movl %eax, dap_lba
    movw $dap, %si
    movb drive, %dl
    movb $0x42, %ah
    int $0x13
    jc failed
    xorw %ax, %ax
    movw %ax, %ds
    movb drive, %dl
    movl boot_lba, %eax
    ljmp $0, $0x6000
failed:
    movw $message, %si
1:  lodsb
    testb %al, %al
    jz 2f
    outb %al, $0xe9
    movb $0x0e, %ah
    int $0x10
    jmp 1b
2:  cli
    hlt
    jmp 2b
.balign 4
dap:
    .byte 0x10, 0
    .word 8, 0, 0x0600
dap_lba:
    .quad 0
drive: .byte 0
message: .asciz "Aether GPT MBR read failed\r\n"
.ascii "AELBA32!"
boot_lba: .long 2048
.org 510
.word 0xaa55
