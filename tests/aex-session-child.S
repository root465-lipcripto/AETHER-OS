.code64
.section .text,"ax",@progbits
.global _start
_start:
    /* Legacy TASK_CREATE grants no filesystem rights to the child. */
    movq $6, %rax
    movabsq $0x0000008000000000, %rdi
    movq $9, %rsi
    int $0x80
    cmpq $-13, %rax
    jne .Lfail

    movq $10, %rax
    movabsq $0x0000008000000000, %rdi
    movq $4096, %rsi
    int $0x80
    cmpq $-13, %rax
    jne .Lfail

    movq $7, %rax
    movabsq $0x0000008000000000, %rdi
    movq $9, %rsi
    xorq %rdx, %rdx
    movabsq $0x0000008000000000, %r10
    movq $1, %r8
    int $0x80
    cmpq $-13, %rax
    jne .Lfail

    movq $8, %rax
    movabsq $0x0000008000000000, %rdi
    movq $9, %rsi
    movabsq $0x0000008000000000, %rdx
    movq $1, %r10
    int $0x80
    cmpq $-13, %rax
    jne .Lfail

    movq $1, %rax
    movabsq $0x0000000100050000, %rdi
    movq $(message_end - message), %rsi
    int $0x80
    cmpq $(message_end - message), %rax
    jne .Lfail
    xorq %rdi, %rdi
    movq $5, %rax
    int $0x80
    ud2
.Lfail:
    movq $1, %rdi
    movq $5, %rax
    int $0x80
    ud2

.section .data,"aw",@progbits
message:
.ascii "AETHER RUN PROGRAM OK\n"
message_end:
