.code64
.section .user_test,"a",@progbits
.balign 16
.global aether_user_test_start
aether_user_test_start:
    movabsq $0x0000000100002000, %rax
    movabsq $0xa37e5afe55aa0011, %rbx
    movq %rbx, (%rax)
    movq $0, %rax
    int $0x80
    cmpq $1, %rax
    jne .Lsyscall_test_failure
    movq $1, %rax
    movabsq $0x0000000100002ffe, %rdi
    movq $4, %rsi
    int $0x80
    cmpq $-14, %rax
    jne .Lsyscall_test_failure
    movq $0x000000000000ffff, %rax
    int $0x80
    cmpq $-38, %rax
    jne .Lsyscall_test_failure
    movq $1, %rax
    movq $257, %rsi
    int $0x80
    cmpq $-7, %rax
    jne .Lsyscall_test_failure
    movq $1, %rax
    leaq aether_user_test_message(%rip), %rdi
    movq $(aether_user_test_message_end-aether_user_test_message), %rsi
    int $0x80
    cmpq $(aether_user_test_message_end-aether_user_test_message), %rax
    jne .Lsyscall_test_failure
    movabsq $0x0000000100003000, %rax
.global aether_user_test_guard_load
aether_user_test_guard_load:
    movb (%rax), %bl
.global aether_user_test_guard_resume
aether_user_test_guard_resume:
    movabsq $0x0000000100002000, %rax
.global aether_user_test_nx_jump
aether_user_test_nx_jump:
    jmp *%rax
.global aether_user_test_nx_resume
aether_user_test_nx_resume:
    movabsq $0x0000000000100000, %rax
.global aether_user_test_supervisor_load
aether_user_test_supervisor_load:
    movq (%rax), %rbx
    ud2
.Lsyscall_test_failure:
    ud2
.balign 8
.global aether_user_test_message
aether_user_test_message:
    .ascii "AETHER CPL3 console write: PASS\r\n"
.global aether_user_test_message_end
aether_user_test_message_end:
.global aether_user_test_end
aether_user_test_end:
