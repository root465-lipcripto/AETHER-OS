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
    movq $11, %rax
    movq %r15, %rdi
    int $0x80
    movabsq $0xffff000000000006, %rcx
    cmpq %rcx, %rax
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
.ascii "AETHER FAULT ISOLATED\n"
message_end:
