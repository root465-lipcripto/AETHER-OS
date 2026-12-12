.code64
.section .text,"ax",@progbits
.global _start
_start:
    movq $16, %rax
    movq $16, %rdi
    movq $16, %rsi
    int $0x80
    testq %rax, %rax
    jle .Lfail
    movq %rax, %r12

    movabsq $0x0000000100050000 + (pixels - data_start), %r13
    movl $256, %ecx
.Lfill:
    movl $0xffffff00, (%r13)
    addq $4, %r13
    loop .Lfill

    movq $17, %rax
    movq %r12, %rdi
    xorq %rsi, %rsi
    movabsq $0x0000000100050000 + (pixels - data_start), %rdx
    movq $1024, %r10
    int $0x80
    cmpq $1024, %rax
    jne .Lfail

    movq $18, %rax
    movq %r12, %rdi
    movq $300, %rsi
    movq $120, %rdx
    int $0x80
    testq %rax, %rax
    jne .Lfail

    movq $1, %rax
    movabsq $0x0000000100050000 + (presented - data_start), %rdi
    movq $(presented_end - presented), %rsi
    int $0x80
.Lwindow_open:
    pause
    jmp .Lwindow_open

.Lfail:
    movq $1, %rax
    movabsq $0x0000000100050000 + (failed - data_start), %rdi
    movq $(failed_end - failed), %rsi
    int $0x80
    movq $1, %rdi
    movq $5, %rax
    int $0x80
    ud2

.section .data,"aw",@progbits
.balign 16
data_start:
presented:
.ascii "AETHER SECOND GRAPHICS SURFACE PRESENTED\n"
presented_end:
failed:
.ascii "AETHER OVERLAY GRAPHICS TEST FAILED\n"
failed_end:
.balign 16
pixels:
.skip 1024, 0
