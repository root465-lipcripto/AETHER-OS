.code64
.section .text,"ax",@progbits
.global _start
_start:
    movl $300000000, %ecx
.Lwork:
    decl %ecx
    jnz .Lwork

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
.ascii "AETHER SLOW CHILD DONE\n"
message_end:
