.code64
.section .text,"ax",@progbits
.global _start
_start:
    movabsq $0x0000000100050000, %rax
    movabsq $0x4145582d44415441, %rcx
    cmpq %rcx, (%rax)
    jne .Lfail
    cmpq $0, 8(%rax)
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
.quad 0x4145582d44415441
