.code64
.section .text,"ax",@progbits
.global _start
_start:
    /* Service clients remain default-deny for AFS and arbitrary handles. */
    movq $7, %rax
    movabsq $0x0000000100090000, %rdi
    movq $1, %rsi
    int $0x80
    cmpq $-13, %rax
    jne .Lfail

    movq $3, %rax
    movabsq $0x000000000000dead, %rdi
    movabsq $0x0000000100050000 + (ping - data_start), %rsi
    movq $4, %rdx
    int $0x80
    cmpq $-9, %rax
    jne .Lfail

    movq $24, %rax
    movabsq $0x0000000100050000 + (service_handle - data_start), %rdi
    movq $8, %rsi
    movabsq $0x0000000100050000 + (sender_handle - data_start), %rdx
    int $0x80
    cmpq $8, %rax
    jne .Lfail
    movabsq $0x0000000100050000 + (sender_handle - data_start), %rdi
    cmpq %r12, (%rdi)
    jne .Lfail

    /* The granted server is visible, but an unrelated handle is not. */
    movq $26, %rax
    movabsq $0x0000000100050000 + (service_handle - data_start), %rdi
    movq (%rdi), %rdi
    int $0x80
    cmpq $1, %rax
    jne .Lfail
    movq $26, %rax
    movabsq $0x000000000000dead, %rdi
    int $0x80
    cmpq $-9, %rax
    jne .Lfail

    movq $3, %rax
    movabsq $0x0000000100050000 + (service_handle - data_start), %rdi
    movq (%rdi), %rdi
    movabsq $0x0000000100050000 + (ping - data_start), %rsi
    movq $4, %rdx
    int $0x80
    cmpq $4, %rax
    jne .Lfail

    movq $24, %rax
    movabsq $0x0000000100050000 + (response_buffer - data_start), %rdi
    movq $4, %rsi
    movabsq $0x0000000100050000 + (sender_handle - data_start), %rdx
    int $0x80
    cmpq $4, %rax
    jne .Lfail
    movabsq $0x0000000100050000 + (sender_handle - data_start), %rdi
    movabsq $0x0000000100050000 + (service_handle - data_start), %rsi
    movq (%rdi), %rdi
    cmpq (%rsi), %rdi
    jne .Lfail
    movabsq $0x0000000100050000 + (response_buffer - data_start), %rsi
    movabsq $0x0000000100050000 + (pong - data_start), %rdi
    movq $4, %rcx
    cld
    repe cmpsb
    jne .Lfail

    /* Server exit revokes its grant before the response receiver resumes. */
    movq $26, %rax
    movabsq $0x0000000100050000 + (service_handle - data_start), %rdi
    movq (%rdi), %rdi
    int $0x80
    cmpq $-9, %rax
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
service_handle:
.quad 0
sender_handle:
.quad 0
ping:
.ascii "ping"
pong:
.ascii "pong"
response_buffer:
.space 4
failed:
.ascii "AETHER IPC SERVICE CLIENT FAILED\n"
failed_end:
