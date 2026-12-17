/* GPT bootstrap. Loaded at 0x6000 by the protective MBR.
   EAX is its first LBA and DL is the BIOS drive number. */
.code16
.section .text
.global _start
_start:
    cli
    cld
    xorw %bx, %bx
    movw %bx, %ds
    movw %bx, %es
    movl %eax, own_lba
    movb %dl, drive
    sti
    movl $1, dap_lba
    movl $0, dap_lba+4
    call read_sector
    call check_header
    cmpl $1, 0x1018
    jne failed
    cmpl $0, 0x101c
    jne failed
    movl 0x1020, %eax
    movl %eax, backup_lba
    movl 0x1024, %eax
    movl %eax, backup_lba+4
    cmpl $0, 0x102c
    jne failed
    movl 0x1028, %eax
    movl %eax, usable_first
    movl 0x1030, %eax
    cmpl $0, 0x1034
    je 1f
    movl $0xffffffff, %eax
1:  movl %eax, usable_last
    movw $0x1038, %si
    movw $disk_id, %di
    movw $8, %cx
    rep movsw
    movl 0x1048, %eax
    movl %eax, table_lba
    movl 0x104c, %eax
    movl %eax, table_lba+4
    movl 0x1058, %eax
    movl %eax, table_crc
    movb $1, scan_entries
    call check_table
    cmpb $1, found
    jne failed

    /* Validate the backup header and its complete entry array. */
    movl backup_lba, %eax
    movl %eax, dap_lba
    movl backup_lba+4, %eax
    movl %eax, dap_lba+4
    call read_sector
    call check_header
    movl 0x1018, %eax
    cmpl backup_lba, %eax
    jne failed
    movl 0x101c, %eax
    cmpl backup_lba+4, %eax
    jne failed
    cmpl $1, 0x1020
    jne failed
    cmpl $0, 0x1024
    jne failed
    movw $0x1038, %si
    movw $disk_id, %di
    movw $8, %cx
    repe cmpsw
    jne failed
    movl 0x1058, %eax
    cmpl table_crc, %eax
    jne failed
    movl 0x1048, %eax
    movl %eax, table_lba
    movl 0x104c, %eax
    movl %eax, table_lba+4
    movb $0, scan_entries
    call check_table

    /* Publish the verified disk GUID for the kernel before E820 is collected. */
    movw $record_magic, %si
    movw $0x4fc0, %di
    movw $4, %cx
    rep movsw
    movw $disk_id, %si
    movw $8, %cx
    rep movsw
    movw $0x4fc0, %si
    movw $24, %cx
    movl $0xffffffff, %eax
    call crc_update
    notl %eax
    movl %eax, 0x4fd8
    movl $0, 0x4fdc
    movl $0x53494241, 0x4fe0

    movl own_lba, %eax
    addl $8, %eax
    jc failed
    movl %eax, dap_lba
    movl $0, dap_lba+4
    movw $0, dap_offset
    movw $0x0800, dap_segment
    movw $8, chunks
load_payload:
    movw $64, dap_count
    call read_dap
    addw $0x0800, dap_segment
    addl $64, dap_lba
    adcl $0, dap_lba+4
    decw chunks
    jnz load_payload
    movb drive, %dl
    ljmp $0, $0x8000

/* Read a single sector into 0000:1000. */
read_sector:
    movw $1, dap_count
    movw $0x1000, dap_offset
    movw $0, dap_segment
read_dap:
    movw $dap, %si
    movb drive, %dl
    movb $0x42, %ah
    pushw %ds
    int $0x13
    popw %ds
    jc failed
    xorw %ax, %ax
    movw %ax, %es
    cld
    ret

/* Header is fixed to the GPT 1.0 format and 128 entries of 128 bytes. */
check_header:
    cmpl $0x20494645, 0x1000
    jne failed
    cmpl $0x54524150, 0x1004
    jne failed
    cmpl $0x00010000, 0x1008
    jne failed
    cmpl $92, 0x100c
    jne failed
    cmpl $0, 0x1014
    jne failed
    cmpl $128, 0x1050
    jne failed
    cmpl $128, 0x1054
    jne failed
    movl 0x1010, %ebx
    movl $0, 0x1010
    movw $0x1000, %si
    movw $92, %cx
    movl $0xffffffff, %eax
    call crc_update
    notl %eax
    cmpl %ebx, %eax
    jne failed
    ret

check_table:
    movl table_lba, %eax
    movl %eax, dap_lba
    movl table_lba+4, %eax
    movl %eax, dap_lba+4
    movl $0xffffffff, running_crc
    movw $32, sectors_left
next_table_sector:
    call read_sector
    movl running_crc, %eax
    movw $0x1000, %si
    movw $512, %cx
    call crc_update
    movl %eax, running_crc
    cmpb $0, scan_entries
    je advance_table
    movw $0x1000, %si
    movw $4, entries_left
scan_entry:
    pushw %si
    movw $bios_type, %di
    movw $8, %cx
    repe cmpsw
    popw %si
    jne next_entry
    cmpb $0, found
    jne failed
    movb $1, found
    cmpl $0, 36(%si)
    jne failed
    cmpl $0, 44(%si)
    jne failed
    movl 32(%si), %eax
    cmpl own_lba, %eax
    jne failed
    cmpl usable_first, %eax
    jb failed
    addl $519, %eax
    jc failed
    cmpl 40(%si), %eax
    ja failed
    movl 40(%si), %eax
    cmpl usable_last, %eax
    ja failed
next_entry:
    addw $128, %si
    decw entries_left
    jnz scan_entry
advance_table:
    addl $1, dap_lba
    adcl $0, dap_lba+4
    decw sectors_left
    jnz next_table_sector
    movl running_crc, %eax
    notl %eax
    cmpl table_crc, %eax
    jne failed
    ret

/* EAX is the running reflected CRC32, DS:SI and CX describe the bytes. */
crc_update:
    testw %cx, %cx
    jz crc_done
crc_byte:
    xorb (%si), %al
    incw %si
    pushw %cx
    movw $8, %cx
crc_bit:
    shrl $1, %eax
    jnc 2f
    xorl $0xedb88320, %eax
2:  loop crc_bit
    popw %cx
    loop crc_byte
crc_done:
    ret

failed:
    movw $message, %si
3:  lodsb
    testb %al, %al
    jz 4f
    outb %al, $0xe9
    movb $0x0e, %ah
    int $0x10
    jmp 3b
4:  cli
    hlt
    jmp 4b

.balign 4
dap:
    .byte 0x10, 0
dap_count: .word 1
dap_offset: .word 0x1000
dap_segment: .word 0
dap_lba: .quad 0
own_lba: .long 0
backup_lba: .quad 0
table_lba: .quad 0
table_crc: .long 0
running_crc: .long 0
usable_first: .long 0
usable_last: .long 0
sectors_left: .word 0
entries_left: .word 0
chunks: .word 0
drive: .byte 0
found: .byte 0
scan_entries: .byte 0
disk_id: .space 16
record_magic: .ascii "AETHBIOS"
bios_type:
    .byte 0x48,0x61,0x68,0x21,0x49,0x64,0x6f,0x6e
    .byte 0x74,0x4e,0x65,0x65,0x64,0x45,0x46,0x49
message: .asciz "Aether GPT bootstrap rejected\r\n"
