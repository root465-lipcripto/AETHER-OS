.code64
.section .text,"ax",@progbits
.global _start
_start:
    movq $4, %rax
    movabsq $0x0000000100071000, %rdi
    movq $8, %rsi
    int $0x80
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
.Lchild_fail:
    movq $265, %rdi
    movq $5, %rax
    int $0x80
    ud2

.section .data,"aw",@progbits
.ascii "child-ok"
