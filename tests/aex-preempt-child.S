.code64
.section .text,"ax",@progbits
.global _start
_start:
    movq $20000000, %rcx
.Lchild_work:
    decq %rcx
    jnz .Lchild_work

    movq $1, %rax
    movabsq $0x0000000100050000, %rdi
    movq $(child_done_end - child_done), %rsi
    int $0x80
    cmpq $(child_done_end - child_done), %rax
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
child_done:
.ascii "AETHER CHILD DONE\n"
child_done_end:
