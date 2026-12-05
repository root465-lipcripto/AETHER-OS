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

    movq $250000000, %rcx
.Lparent_work:
    decq %rcx
    jnz .Lparent_work

    movq $1, %rax
    movabsq $0x0000000100050010, %rdi
    movq $(parent_done_end - parent_done), %rsi
    int $0x80
    cmpq $(parent_done_end - parent_done), %rax
    jne .Lfail

    movq $11, %rax
    movq %r15, %rdi
    int $0x80
    testq %rax, %rax
    jne .Lfail
    movq $1, %rax
    movabsq $0x0000000100050023, %rdi
    movq $(parent_wait_end - parent_wait), %rsi
    int $0x80
    cmpq $(parent_wait_end - parent_wait), %rax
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
.ascii "burn"
.space 12
parent_done:
.ascii "AETHER PARENT DONE\n"
parent_done_end:
parent_wait:
.ascii "AETHER PARENT WAIT OK\n"
parent_wait_end:
