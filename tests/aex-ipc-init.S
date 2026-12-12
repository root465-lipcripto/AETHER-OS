.code64
.section .text,"ax",@progbits
.global _start
_start:
    movq $13, %rax
    movabsq $0x0000000100050000 + (service_name - data_start), %rdi
    movq $(service_name_end - service_name), %rsi
    xorq %rdx, %rdx
    int $0x80
    testq %rax, %rax
    jle .Lfail
    movq %rax, %r14

    movq $13, %rax
    movabsq $0x0000000100050000 + (client_name - data_start), %rdi
    movq $(client_name_end - client_name), %rsi
    xorq %rdx, %rdx
    int $0x80
    testq %rax, %rax
    jle .Lfail
    movq %rax, %r15

    movq $25, %rax
    movq %r14, %rdi
    xorq %rsi, %rsi
    int $0x80
    cmpq $-9, %rax
    jne .Lfail

    /* Grant each sibling only the right to send messages to the other. */
    movq $25, %rax
    movq %r14, %rdi
    movq %r15, %rsi
    int $0x80
    testq %rax, %rax
    jne .Lfail
    /* Repeating the same grant is explicitly idempotent. */
    movq $25, %rax
    movq %r14, %rdi
    movq %r15, %rsi
    int $0x80
    testq %rax, %rax
    jne .Lfail
    movq $25, %rax
    movq %r15, %rdi
    movq %r14, %rsi
    int $0x80
    testq %rax, %rax
    jne .Lfail

    /* Pass the service handle to the client over the parent-child channel. */
    movabsq $0x0000000100050000 + (service_handle - data_start), %rdi
    movq %r14, (%rdi)
    movq $3, %rax
    movq %r15, %rdi
    movabsq $0x0000000100050000 + (service_handle - data_start), %rsi
    movq $8, %rdx
    int $0x80
    cmpq $8, %rax
    jne .Lfail

    movq $11, %rax
    movq %r15, %rdi
    int $0x80
    testq %rax, %rax
    jne .Lfail
    movq $11, %rax
    movq %r14, %rdi
    int $0x80
    testq %rax, %rax
    jne .Lfail

    movq $1, %rax
    movabsq $0x0000000100050000 + (passed - data_start), %rdi
    movq $(passed_end - passed), %rsi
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
service_name:
.ascii "service"
service_name_end:
client_name:
.ascii "client"
client_name_end:
passed:
.ascii "AETHER IPC SERVICE CHANNEL TEST PASSED\n"
passed_end:
failed:
.ascii "AETHER IPC SERVICE CHANNEL TEST FAILED\n"
failed_end:
.balign 8
service_handle:
.quad 0
