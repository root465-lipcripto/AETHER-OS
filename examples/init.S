.code64
.section .text,"ax",@progbits
.global _start
_start:
    movq $0, %rax
    int $0x80
    cmpq $1, %rax
    jne .Linit_version_fail

    movq $1, %rax
    movabsq $0x0000000100050000, %rdi
    movq $29, %rsi
    int $0x80
    cmpq $29, %rax
    jne .Linit_fail

    movabsq $0x4145582d52554e31, %rdi
    movq $5, %rax
    int $0x80
    ud2

.Linit_version_fail:
    movq $284, %rdi
    jmp .Lexit_fail
.Linit_fail:
    movq $285, %rdi
.Lexit_fail:
    movq $5, %rax
    int $0x80
    ud2

.section .data,"aw",@progbits
.ascii "AETHER INIT AEX USER MODE OK\n"
