.code64
.section .text,"ax",@progbits
.global _start
_start:
    movq $6, %rax
    movabsq $0x0000000100050000, %rdi
    movq $4, %rsi
    int $0x80
    testq %rax, %rax
    js .Lfail
    movq %rax, %r15
    movq $1000000, %r14
.Lpoll:
    movq $12, %rax
    movq %r15, %rdi
    int $0x80
    cmpq $2, %rax
    je .Lterminate
    decq %r14
    jnz .Lpoll
    jmp .Lfail
.Lterminate:
    movq $15, %rax
    movq %r15, %rdi
    int $0x80
    testq %rax, %rax
    jne .Lfail
    movq $11, %rax
    movq %r15, %rdi
    int $0x80
    cmpq $-125, %rax
    jne .Lfail
    movq $1, %rax
    movabsq $0x0000000100050004, %rdi
    movq $(message_end - message), %rsi
    int $0x80
    cmpq $(message_end - message), %rax
    jne .Lfail
    movabsq $0x4145582d52554e31, %rdi
    jmp .Lexit
.Lfail:
    movq $1, %rdi
.Lexit:
    movq $5, %rax
    int $0x80
    ud2
.section .data,"aw",@progbits
.ascii "burn"
message:
.ascii "AETHER REMOTE TERMINATION OK\n"
message_end:
