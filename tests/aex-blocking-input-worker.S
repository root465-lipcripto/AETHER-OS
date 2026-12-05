.code64
.section .text,"ax",@progbits
.global _start
_start:
    movq $1, %rax
    movabsq $0x0000000100050000, %rdi
    movq $(worker_marker_end - worker_marker), %rsi
    int $0x80
    cmpq $(worker_marker_end - worker_marker), %rax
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
worker_marker:
.ascii "AETHER INPUT CHILD RAN\n"
worker_marker_end:
