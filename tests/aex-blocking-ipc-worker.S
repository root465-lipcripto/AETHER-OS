.code64
.section .text,"ax",@progbits
.global _start
_start:
    /* Give the parent time to enter the blocked receive path. */
    movl $30000000, %ecx
.Ldelay:
    loop .Ldelay

    movq $3, %rax
    movq %r12, %rdi
    movabsq $0x0000000100050000 + (message - data_start), %rsi
    movq $(message_end - message), %rdx
    int $0x80
    cmpq $(message_end - message), %rax
    jne .Lfail

    movq $1, %rax
    movabsq $0x0000000100050000 + (sent - data_start), %rdi
    movq $(sent_end - sent), %rsi
    int $0x80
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
message:
.ascii "wake-from-child"
message_end:
sent:
.ascii "AETHER IPC CHILD MESSAGE SENT\n"
sent_end:
failed:
.ascii "AETHER IPC WORKER SEND FAILED\n"
failed_end:
