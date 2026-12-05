.code64
.section .text,"ax",@progbits
.global _start
_start:
    /* AFS read/list is delegated; file writes and further escalation are denied. */
    movq $10, %rax
    movabsq $0x0000000100050100, %rdi
    movq $512, %rsi
    int $0x80
    testq %rax, %rax
    jle .Lchild_fail

    movq $7, %rax
    movabsq $0x0000000100050008, %rdi
    movq $11, %rsi
    xorq %rdx, %rdx
    movabsq $0x0000000100050100, %r10
    movq $1, %r8
    int $0x80
    cmpq $1, %rax
    jne .Lchild_fail

    movq $8, %rax
    movabsq $0x0000000100050000, %rdi
    movq $8, %rsi
    movabsq $0x0000000100050000, %rdx
    movq $1, %r10
    int $0x80
    cmpq $-13, %rax
    jne .Lchild_fail

    movq $13, %rax
    movabsq $0x0000000100050000, %rdi
    movq $8, %rsi
    movq $2, %rdx /* A read-only task cannot delegate write authority. */
    int $0x80
    cmpq $-1, %rax
    jne .Lchild_fail

.Lreceive:
    movq $4, %rax
    movabsq $0x0000000100071000, %rdi
    movq $8, %rsi
    int $0x80
    cmpq $-11, %rax
    je .Lyield_receive
    cmpq $8, %rax
    jne .Lchild_fail
    movabsq $0x6b6f2d6e77617073, %rax /* "spawn-ok" */
    movabsq $0x0000000100071000, %r14
    cmpq %rax, (%r14)
    jne .Lchild_fail

    movq $3, %rax
    movq %r12, %rdi
    movabsq $0x0000000100050000, %rsi
    movq $8, %rdx
    int $0x80
    cmpq $8, %rax
    jne .Lchild_fail
    movabsq $0x4145582d52554e31, %rdi
    movq $5, %rax
    int $0x80
    ud2
.Lyield_receive:
    movq $2, %rax
    int $0x80
    jmp .Lreceive
.Lchild_fail:
    movq $265, %rdi
    movq $5, %rax
    int $0x80
    ud2

.section .data,"aw",@progbits
.ascii "child-ok"
.asciz "payload.bin"
.space 8
.space 512
