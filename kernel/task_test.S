.code64
.section .user_task,"a",@progbits
.balign 16
.global aether_task_sender
aether_task_sender:
    /* Invalid capability, pointer and size must fail without damaging IPC. */
    movq $3, %rax
    movq $0xdeadbeef, %rdi
    movabsq $0x0000000100004100, %rsi
    movq $8, %rdx
    int $0x80
    cmpq $-9, %rax
    jne .Ltask_fail
    movq $3, %rax
    movq %r12, %rdi
    movq $0x0000000100004fff, %rsi
    movq $8, %rdx
    int $0x80
    cmpq $-14, %rax
    jne .Ltask_fail
    movq $3, %rax
    movq %r12, %rdi
    movabsq $0x0000000100004100, %rsi
    movq $65, %rdx
    int $0x80
    cmpq $-7, %rax
    jne .Ltask_fail
    movq $3, %rax
    movq %r12, %rdi
    movabsq $0x0000000100004100, %rsi
    movq $8, %rdx
    int $0x80
    cmpq $8, %rax
    jne .Ltask_fail
    movq $2, %rax
    int $0x80
.Lsender_wait_reply:
    movq $4, %rax
    movabsq $0x0000000100004110, %rdi
    movq $64, %rsi
    int $0x80
    cmpq $-11, %rax
    jne .Lsender_have_reply
    movq $2, %rax
    int $0x80
    jmp .Lsender_wait_reply
.Lsender_have_reply:
    cmpq $8, %rax
    jne .Ltask_fail
    movabsq $0x41434b2d41455448, %rax
    movabsq $0x0000000100004110, %r13
    cmpq %rax, (%r13)
    jne .Ltask_fail
    movq $5, %rax
    int $0x80
    ud2

.global aether_task_receiver
aether_task_receiver:
    movq $2, %rax
    int $0x80
    movq $4, %rax
    movabsq $0x0000000100004110, %rdi
    movq $64, %rsi
    int $0x80
    cmpq $8, %rax
    jne .Ltask_fail
    movabsq $0x4145544845522d31, %rax
    movabsq $0x0000000100004110, %r13
    cmpq %rax, (%r13)
    jne .Ltask_fail
    movq $3, %rax
    movq %r12, %rdi
    movabsq $0x0000000100004108, %rsi
    movq $8, %rdx
    int $0x80
    cmpq $8, %rax
    jne .Ltask_fail
    movq $5, %rax
    int $0x80
    ud2

.Ltask_fail:
    ud2
.balign 8
.global aether_task_code_end
aether_task_code_end:
