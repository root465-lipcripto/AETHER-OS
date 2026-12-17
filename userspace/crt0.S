.code64
.section .text.start,"ax",@progbits
.global _start
.type _start,@function
_start:
    andq $-16, %rsp
    movq %rdi, %r13
    movq %rsi, %r14
    call aether_tls_initialize
    testq %rax, %rax
    jnz .Ltls_failed
    movq %r13, %rdi
    movq %r14, %rsi
    movq %r12, %rdx
    call aether_main
    jmp .Lexit
.Ltls_failed:
    movq $-12, %rax
.Lexit:
    movq %rax, %rdi
    movq $5, %rax
    int $0x80
    ud2
.size _start, .-_start
