.code64
.section .text,"ax",@progbits
.global _start
_start:
    /* Invalid user ranges and oversized names must fail before file lookup. */
    movq $6, %rax
    movabsq $0x0000008000000000, %rdi
    movq $9, %rsi
    int $0x80
    cmpq $-14, %rax
    jne .Lspawn_fail_1

    movq $6, %rax
    movabsq $0x0000000100050000, %rdi
    movq $57, %rsi
    int $0x80
    cmpq $-7, %rax
    jne .Lspawn_fail_2

    /* A missing executable has a distinct error from invalid AEX data. */
    movq $6, %rax
    movabsq $0x000000010005000a, %rdi
    movq $11, %rsi
    int $0x80
    cmpq $-2, %rax
    jne .Lspawn_fail_3

    movq $6, %rax
    movabsq $0x0000000100050016, %rdi
    movq $10, %rsi
    int $0x80
    cmpq $-8, %rax
    jne .Lspawn_fail_4

    /* Scoped capability tables reject unmapped, oversized, and invalid entries. */
    movq $14, %rax
    movabsq $0x0000000100050000, %rdi
    movq $9, %rsi
    xorq %rdx, %rdx
    movabsq $0x0000008000000000, %r10
    movq $1, %r8
    int $0x80
    cmpq $-14, %rax
    jne .Lspawn_fail_10

    movq $14, %rax
    movabsq $0x0000000100050000, %rdi
    movq $9, %rsi
    xorq %rdx, %rdx
    movabsq $0x00000001000500f0, %r10
    movq $1, %r8
    int $0x80
    cmpq $-22, %rax
    jne .Lspawn_fail_10

    movq $14, %rax
    movabsq $0x0000000100050000, %rdi
    movq $9, %rsi
    xorq %rdx, %rdx
    xorq %r10, %r10
    movq $9, %r8
    int $0x80
    cmpq $-7, %rax
    jne .Lspawn_fail_10

    /* Create the first child with only its explicitly scoped file rights. */
    movq $6, %rax
    movabsq $0x0000000100050000, %rdi
    movq $9, %rsi
    xorq %rdx, %rdx /* Give the child no root-wide AFS rights. */
    movabsq $0x0000000100050030, %r10
    movq $3, %r8
    movq $14, %rax
    int $0x80
    testq %rax, %rax
    jle .Lspawn_fail_5
    movq %rax, %r13

    /* Status is scoped to the caller's immediate child and reports a valid lifecycle state. */
    movq $12, %rax
    movq %r13, %rdi
    int $0x80
    cmpq $1, %rax
    jl .Lspawn_fail_9_status_range
    cmpq $4, %rax
    jg .Lspawn_fail_9_status_range
    je .Lspawn_first_status_done
    testq %rdx, %rdx
    jne .Lspawn_fail_9_status_value
.Lspawn_first_status_done:

    /* Reject a genuinely unknown right bit. */
    movq $13, %rax
    movabsq $0x0000000100050000, %rdi
    movq $9, %rsi
    movq $512, %rdx /* 0x80 is SYSTEM_CONTROL; 0x200 is genuinely unknown. */
    int $0x80
    cmpq $-22, %rax
    jne .Lspawn_fail_9_unknown_right
    movq $12, %rax
    movabsq $0x00000000deadbeef, %rdi
    int $0x80
    cmpq $-9, %rax
    jne .Lspawn_fail_9_unknown_handle

    /* A parent can own several children and wait for either handle. */
    movq $6, %rax
    movabsq $0x00000001000500b0, %rdi
    movq $9, %rsi
    int $0x80
    testq %rax, %rax
    jle .Lspawn_fail_6
    movq %rax, %r14

    movq $12, %rax
    movq %r14, %rdi
    int $0x80
    cmpq $1, %rax
    jl .Lspawn_fail_9_second_status
    cmpq $4, %rax
    jg .Lspawn_fail_9_second_status

    /* Reap the second child while the first remains live. */
    movq $11, %rax
    movq %r14, %rdi
    int $0x80
    movabsq $0x4145582d52554e31, %r14
    cmpq %r14, %rax
    jne .Lspawn_fail_6

    /* Use the returned handle for parent-to-child IPC, then resume after yield. */
    movq %r13, %rdi
    movq $3, %rax
    movabsq $0x0000000100050021, %rsi
    movq $8, %rdx
    int $0x80
    cmpq $8, %rax
    jne .Lspawn_fail_7
    movq $2, %rax
    int $0x80

    subq $16, %rsp /* Writable, task-owned IPC receive buffer. */
.Lspawn_receive:
    /* Wait until the nested authorized executable has also returned. */
    movq $4, %rax
    movq %rsp, %rdi
    movq $8, %rsi
    int $0x80
    cmpq $-11, %rax
    je .Lspawn_receive_yield
    cmpq $8, %rax
    jne .Lspawn_fail_8
    movabsq $0x6b6f2d646c696863, %rax /* "child-ok" */
    movq %rsp, %r14
    cmpq %rax, (%r14)
    jne .Lspawn_fail_8
    jmp .Lspawn_receive_done
.Lspawn_receive_yield:
    movq $12, %rax
    movq %r13, %rdi
    int $0x80
    cmpq $4, %rax
    je .Lspawn_fail_11
    movq $2, %rax
    int $0x80
    jmp .Lspawn_receive
.Lspawn_receive_done:

    /* Reap the first child after it has replied. */
    movq $11, %rax
    movq %r13, %rdi
    int $0x80
    movabsq $0x4145582d52554e31, %r14
    cmpq %r14, %rax
    jne .Lspawn_fail_8

    movabsq $0x4145582d52554e31, %rdi
    movq $5, %rax
    int $0x80
    ud2
.Lspawn_fail_1:
    movq $257, %rdi
    jmp .Lexit_fail
.Lspawn_fail_2:
    movq $258, %rdi
    jmp .Lexit_fail
.Lspawn_fail_3:
    movq $259, %rdi
    jmp .Lexit_fail
.Lspawn_fail_4:
    movq $260, %rdi
    jmp .Lexit_fail
.Lspawn_fail_5:
    movq $261, %rdi
    jmp .Lexit_fail
.Lspawn_fail_6:
    movq $262, %rdi
    jmp .Lexit_fail
.Lspawn_fail_7:
    movq $263, %rdi
    jmp .Lexit_fail
.Lspawn_fail_8:
    movq $264, %rdi
    jmp .Lexit_fail
.Lspawn_fail_9_status_range:
    movq $286, %rdi
    jmp .Lexit_fail
.Lspawn_fail_9_status_value:
    movq $287, %rdi
    jmp .Lexit_fail
.Lspawn_fail_9_unknown_right:
    movq $288, %rdi
    jmp .Lexit_fail
.Lspawn_fail_9_unknown_handle:
    movq $289, %rdi
    jmp .Lexit_fail
.Lspawn_fail_9_second_status:
    movq $290, %rdi
    jmp .Lexit_fail
.Lspawn_fail_10:
    movq $267, %rdi
    jmp .Lexit_fail
.Lspawn_fail_11:
    movq $268, %rdi
.Lexit_fail:
    movq $5, %rax
    int $0x80
    ud2

.section .data,"aw",@progbits
.asciz "child.aex"
.asciz "missing.aex"
.asciz "broken.aex"
.ascii "spawn-ok"
.balign 8
file_caps:
.ascii "payload.bin"
.zero 45
.long 11
.long 1
.ascii "childout"
.zero 48
.long 8
.long 2
.ascii "smoke.aex"
.zero 47
.long 9
.long 4
.ascii "payload.bin"
.zero 45
.long 11
.long 8
