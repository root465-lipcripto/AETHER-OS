.code64
.section .text,"ax",@progbits
.global _start
_start:
    /* Persist a two-block file from ring 3, then read it back through a syscall. */
    movq $8, %rax
    movabsq $0x0000000100050000, %rdi
    movq $9, %rsi
    movabsq $0x000000010005000a, %rdx
    movq $5000, %r10
    int $0x80
    cmpq $5000, %rax
    jne .Lfs_fail_1

    /* AFS_SPACE returns a checked 4 KiB block snapshot for read-capable tasks. */
    movq $64, %rax
    movabsq $0x0000000100052729, %rdi
    int $0x80
    testq %rax, %rax
    jne .Lfs_fail_10
    movabsq $0x0000000100052729, %rdi
    movq 0(%rdi), %rax
    testq %rax, %rax
    jz .Lfs_fail_10
    cmpq 8(%rdi), %rax
    jbe .Lfs_fail_10
    cmpl $4096, 16(%rdi)
    jne .Lfs_fail_10
    cmpl $0, 20(%rdi)
    jne .Lfs_fail_10
    movq $64, %rax
    movabsq $0x0000008000000000, %rdi
    int $0x80
    cmpq $-14, %rax
    jne .Lfs_fail_11

    movq $7, %rax
    movabsq $0x0000000100050000, %rdi
    movq $9, %rsi
    xorq %rdx, %rdx
    movabsq $0x0000000100051392, %r10
    movq $5000, %r8
    int $0x80
    cmpq $5000, %rax
    jne .Lfs_fail_2

    movabsq $0x000000010005000a, %rsi
    movabsq $0x0000000100051392, %rdi
    movq $5000, %rcx
    cld
    repe cmpsb
    jne .Lfs_fail_3

    /* A non-zero offset can cross a block boundary and stops at EOF. */
    movq $7, %rax
    movabsq $0x0000000100050000, %rdi
    movq $9, %rsi
    movq $4980, %rdx
    movabsq $0x0000000100051392, %r10
    movq $40, %r8
    int $0x80
    cmpq $20, %rax
    jne .Lfs_fail_3
    movabsq $0x000000010005137e, %rsi
    movabsq $0x0000000100051392, %rdi
    movq $20, %rcx
    repe cmpsb
    jne .Lfs_fail_3

    /* EOF returns zero; missing files and invalid user ranges are distinct errors. */
    movq $7, %rax
    movabsq $0x0000000100050000, %rdi
    movq $9, %rsi
    movq $5000, %rdx
    movabsq $0x0000000100051392, %r10
    movq $5000, %r8
    int $0x80
    testq %rax, %rax
    jne .Lfs_fail_4

    movq $7, %rax
    movabsq $0x000000010005271a, %rdi
    movq $7, %rsi
    xorq %rdx, %rdx
    movabsq $0x0000000100051392, %r10
    movq $5000, %r8
    int $0x80
    cmpq $-2, %rax
    jne .Lfs_fail_5

    movq $7, %rax
    movabsq $0x0000008000000000, %rdi
    movq $9, %rsi
    xorq %rdx, %rdx
    movabsq $0x0000000100050018, %r10
    movq $14, %r8
    int $0x80
    cmpq $-14, %rax
    jne .Lfs_fail_6

    movq $7, %rax
    movabsq $0x0000000100050000, %rdi
    movq $9, %rsi
    xorq %rdx, %rdx
    movabsq $0x0000000100051392, %r10
    movq $65537, %r8
    int $0x80
    cmpq $-7, %rax
    jne .Lfs_fail_7

    movq $8, %rax
    movabsq $0x0000000100050000, %rdi
    movq $9, %rsi
    movabsq $0x0000008000000000, %rdx
    movq $1, %r10
    int $0x80
    cmpq $-14, %rax
    jne .Lfs_fail_8

    movq $8, %rax
    movabsq $0x0000000100052721, %rdi
    movq $8, %rsi
    movabsq $0x000000010005000a, %rdx
    movq $1, %r10
    int $0x80
    cmpq $-22, %rax
    jne .Lfs_fail_9

    movabsq $0x4145582d52554e31, %rdi
    movq $5, %rax
    int $0x80
    ud2
.Lfs_fail_1:
    movq $266, %rdi
    jmp .Lexit_fail
.Lfs_fail_2:
    movq $267, %rdi
    jmp .Lexit_fail
.Lfs_fail_3:
    movq $268, %rdi
    jmp .Lexit_fail
.Lfs_fail_4:
    movq $269, %rdi
    jmp .Lexit_fail
.Lfs_fail_5:
    movq $270, %rdi
    jmp .Lexit_fail
.Lfs_fail_6:
    movq $271, %rdi
    jmp .Lexit_fail
.Lfs_fail_7:
    movq $272, %rdi
    jmp .Lexit_fail
.Lfs_fail_8:
    movq $273, %rdi
    jmp .Lexit_fail
.Lfs_fail_9:
    movq $274, %rdi
    jmp .Lexit_fail
.Lfs_fail_10:
    movq $275, %rdi
    jmp .Lexit_fail
.Lfs_fail_11:
    movq $276, %rdi
.Lexit_fail:
    movq $5, %rax
    int $0x80
    ud2

.section .data,"aw",@progbits
.ascii "ring3.txt\0"
.fill 5000, 1, 0x41
.space 5000
.ascii "missing"
.ascii "bad/name"
.space 24
