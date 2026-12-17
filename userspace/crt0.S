.code64
.section .text.start,"ax",@progbits
.global _start
.type _start,@function
_start:
    andq $-16, %rsp
    movq %r12, %rdx
    call aether_main
    movq %rax, %rdi
    movq $5, %rax
    int $0x80
    ud2
.size _start, .-_start
