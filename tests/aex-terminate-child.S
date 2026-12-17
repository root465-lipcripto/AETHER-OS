.code64
.section .text,"ax",@progbits
.global _start
_start:
    jmp _start
.section .data,"aw",@progbits
.byte 0
