.code64
.section .text,"ax",@progbits
.global _start
_start:
    /* Start a delayed child so IPC_RECEIVE_BLOCKING must sleep and be woken. */
    movq $13, %rax
    movabsq $0x0000000100050000 + (worker_name - data_start), %rdi
    movq $(worker_name_end - worker_name), %rsi
    movq $4, %rdx
    int $0x80
    testq %rax, %rax
    jle .Lfail
    movq %rax, %r14

    movq $4, %rax
    movabsq $0x0000000100050000 + (message_buffer - data_start), %rdi
    movq $64, %rsi
    int $0x80
    cmpq $-11, %rax
    jne .Lfail

    movq $22, %rax
    movabsq $0x0000000100090000, %rdi
    movq $8, %rsi
    int $0x80
    cmpq $-14, %rax
    jne .Lfail

    movq $22, %rax
    movabsq $0x0000000100050000 + (message_buffer - data_start), %rdi
    movq $65, %rsi
    int $0x80
    cmpq $-7, %rax
    jne .Lfail

    movq $1, %rax
    movabsq $0x0000000100050000 + (waiting - data_start), %rdi
    movq $(waiting_end - waiting), %rsi
    int $0x80

    movq $22, %rax
    movabsq $0x0000000100050000 + (message_buffer - data_start), %rdi
    movq $64, %rsi
    int $0x80
    cmpq $(message_end - message), %rax
    jne .Lfail

    cld
    movabsq $0x0000000100050000 + (message_buffer - data_start), %rsi
    movabsq $0x0000000100050000 + (message - data_start), %rdi
    movq $(message_end - message), %rcx
    repe cmpsb
    jne .Lfail

    movq $1, %rax
    movabsq $0x0000000100050000 + (passed - data_start), %rdi
    movq $(passed_end - passed), %rsi
    int $0x80

    movq $11, %rax
    movq %r14, %rdi
    int $0x80
    cmpq $0, %rax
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
worker_name:
.ascii "worker"
worker_name_end:
waiting:
.ascii "AETHER IPC SERVER WAITING\n"
waiting_end:
passed:
.ascii "AETHER IPC BLOCKING RECEIVE PASSED\n"
passed_end:
failed:
.ascii "AETHER IPC BLOCKING RECEIVE FAILED\n"
failed_end:
message:
.ascii "wake-from-child"
message_end:
message_buffer:
.space 64
