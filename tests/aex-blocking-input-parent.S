.code64
.section .text,"ax",@progbits
.global _start
_start:
    movq $6, %rax
    movabsq $0x0000000100050000, %rdi
    movq $6, %rsi
    int $0x80
    testq %rax, %rax
    jle .Lfail
    movq %rax, %r15

    movq $9, %rax
    movabsq $0x0000000100050010, %rdi
    movq $16, %rsi
    int $0x80
    cmpq $1, %rax
    jne .Lfail
    movabsq $0x0000000100050010, %r14
    cmpb $'x', (%r14)
    jne .Lfail

    /* The worker finishes while this task is blocked in CONSOLE_READ. */
    movq $12, %rax
    movq %r15, %rdi
    int $0x80
    cmpq $4, %rax
    jne .Lfail
    movabsq $0x4145582d52554e31, %r13
    cmpq %r13, %rdx
    jne .Lfail
    movq $11, %rax
    movq %r15, %rdi
    int $0x80
    cmpq %r13, %rax
    jne .Lfail

    movq $1, %rax
    movabsq $0x0000000100050020, %rdi
    movq $(parent_done_end - parent_done), %rsi
    int $0x80
    cmpq $(parent_done_end - parent_done), %rax
    jne .Lfail
    movabsq $0x4145582d52554e31, %rdi
    movq $5, %rax
    int $0x80
    ud2
.Lfail:
    movq $1, %rdi
    movq $5, %rax
    int $0x80
    ud2

.section .data,"aw",@progbits
.ascii "worker"
.space 10
.space 16
parent_done:
.ascii "AETHER INPUT SCHEDULER PASS\n"
parent_done_end:
