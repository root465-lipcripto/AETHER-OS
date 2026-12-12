.code64
.section .text,"ax",@progbits
.global _start
_start:
    movq $24, %rax
    movabsq $0x0000000100050000 + (request_buffer - data_start), %rdi
    movq $4, %rsi
    movabsq $0x0000000100050000 + (sender_handle - data_start), %rdx
    int $0x80
    cmpq $4, %rax
    jne .Lfail
    movabsq $0x0000000100050000 + (request_buffer - data_start), %rsi
    movabsq $0x0000000100050000 + (ping - data_start), %rdi
    movq $4, %rcx
    cld
    repe cmpsb
    jne .Lfail

    /* Let the client block in its reply receive before answering. */
    movl $30000000, %ecx
.Ldelay:
    loop .Ldelay

    movq $3, %rax
    movabsq $0x0000000100050000 + (sender_handle - data_start), %rdi
    movq (%rdi), %rdi
    movabsq $0x0000000100050000 + (pong - data_start), %rsi
    movq $4, %rdx
    int $0x80
    cmpq $4, %rax
    jne .Lfail
    xorq %rdi, %rdi
    movq $5, %rax
    int $0x80
    ud2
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
ping:
.ascii "ping"
pong:
.ascii "pong"
failed:
.ascii "AETHER IPC SERVICE REQUEST FAILED\n"
failed_end:
sender_handle:
.quad 0
request_buffer:
.space 4
