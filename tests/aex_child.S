.code64
.section .text,"ax",@progbits
.global _start
_start:
    /* A child cannot terminate its parent even when it knows the parent's handle. */
    movq $15, %rax
    movq %r12, %rdi
    int $0x80
    cmpq $-9, %rax
    jne .Lchild_fail_14

    /* Named read capability does not expose the directory or other files. */
    movq $10, %rax
    movabsq $0x0000000100050100, %rdi
    movq $512, %rsi
    int $0x80
    cmpq $-13, %rax
    jne .Lchild_fail_1

    /* A named file-read capability does not reveal global volume capacity. */
    movq $64, %rax
    movabsq $0x0000000100050100, %rdi
    int $0x80
    cmpq $-13, %rax
    jne .Lchild_fail_15

    movq $7, %rax
    movabsq $0x0000000100050008, %rdi
    movq $11, %rsi
    xorq %rdx, %rdx
    movabsq $0x0000000100050100, %r10
    movq $1, %r8
    int $0x80
    cmpq $1, %rax
    jne .Lchild_fail_2
    movabsq $0x0000000100050100, %r14
    cmpb $3, (%r14)
    jne .Lchild_fail_3

    movq $7, %rax
    movabsq $0x0000000100050014, %rdi
    movq $9, %rsi
    xorq %rdx, %rdx
    movabsq $0x0000000100050100, %r10
    movq $1, %r8
    int $0x80
    cmpq $-13, %rax
    jne .Lchild_fail_4

    movq $8, %rax
    movabsq $0x0000000100050008, %rdi
    movq $8, %rsi
    movabsq $0x0000000100050000, %rdx
    movq $1, %r10
    int $0x80
    cmpq $-13, %rax
    jne .Lchild_fail_5

    movq $8, %rax
    movabsq $0x000000010005001e, %rdi
    movq $8, %rsi
    movabsq $0x0000000100050180, %rdx
    movq $6, %r10
    int $0x80
    cmpq $6, %rax
    jne .Lchild_fail_6

    /* A file-scoped execute right runs this AEX and no other name. */
    movq $14, %rax
    movabsq $0x0000000100050032, %rdi
    movq $9, %rsi
    xorq %rdx, %rdx
    xorq %r10, %r10
    xorq %r8, %r8
    int $0x80
    testq %rax, %rax
    jle .Lchild_fail_12
    movq %rax, %r13

    /* Keep the nested child alive until it exits and reap it. */
    movq $11, %rax
    movq %r13, %rdi
    int $0x80
    movabsq $0x4145582d52554e31, %r14
    cmpq %r14, %rax
    jne .Lchild_fail_13

    /* No capability exists for this neighboring AEX filename. */
    movq $14, %rax
    movabsq $0x0000000100050027, %rdi
    movq $10, %rsi
    xorq %rdx, %rdx
    xorq %r10, %r10
    xorq %r8, %r8
    int $0x80
    cmpq $-13, %rax
    jne .Lchild_fail_8

    /* A child cannot delegate write to a file for which it has no right. */
    movq $14, %rax
    movabsq $0x0000000100050032, %rdi
    movq $9, %rsi
    xorq %rdx, %rdx
    movabsq $0x0000000100050200, %r10
    movq $1, %r8
    int $0x80
    cmpq $-1, %rax
    jne .Lchild_fail_9

    movq $6, %rax
    movabsq $0x0000000100050032, %rdi
    movq $9, %rsi
    int $0x80
    cmpq $-13, %rax
    jne .Lchild_fail_10

    movq $13, %rax
    movabsq $0x0000000100050032, %rdi
    movq $9, %rsi
    movq $2, %rdx
    int $0x80
    cmpq $-13, %rax
    jne .Lchild_fail_11

    subq $16, %rsp /* Writable, task-owned IPC receive buffer. */
.Lreceive:
    movq $4, %rax
    movq %rsp, %rdi
    movq $8, %rsi
    int $0x80
    cmpq $-11, %rax
    je .Lyield_receive
    cmpq $8, %rax
    jne .Lchild_receive_fail
    movabsq $0x6b6f2d6e77617073, %rax /* "spawn-ok" */
    movq %rsp, %r14
    cmpq %rax, (%r14)
    jne .Lchild_payload_fail

    movq $3, %rax
    movq %r12, %rdi
    movabsq $0x0000000100050000, %rsi
    movq $8, %rdx
    int $0x80
    cmpq $8, %rax
    jne .Lchild_send_fail
    movabsq $0x4145582d52554e31, %rdi
    movq $5, %rax
    int $0x80
    ud2
.Lyield_receive:
    movq $2, %rax
    int $0x80
    jmp .Lreceive
.Lchild_receive_fail:
    movq $281, %rdi
    jmp .Lchild_fail_exit
.Lchild_payload_fail:
    movq $282, %rdi
    jmp .Lchild_fail_exit
.Lchild_send_fail:
    movq $283, %rdi
.Lchild_fail_exit:
    movq $5, %rax
    int $0x80
    ud2
.Lchild_fail_1:
    movq $271, %rdi
    jmp .Lchild_fail_exit
.Lchild_fail_2:
    movq $272, %rdi
    jmp .Lchild_fail_exit
.Lchild_fail_3:
    movq $273, %rdi
    jmp .Lchild_fail_exit
.Lchild_fail_4:
    movq $274, %rdi
    jmp .Lchild_fail_exit
.Lchild_fail_5:
    movq $275, %rdi
    jmp .Lchild_fail_exit
.Lchild_fail_6:
    movq $276, %rdi
    jmp .Lchild_fail_exit
.Lchild_fail_7:
    movq $277, %rdi
    jmp .Lchild_fail_exit
.Lchild_fail_8:
    movq $278, %rdi
    jmp .Lchild_fail_exit
.Lchild_fail_9:
    movq $279, %rdi
    jmp .Lchild_fail_exit
.Lchild_fail_10:
    movq $280, %rdi
    jmp .Lchild_fail_exit
.Lchild_fail_11:
    movq $281, %rdi
    jmp .Lchild_fail_exit
.Lchild_fail_12:
    movq $282, %rdi
    jmp .Lchild_fail_exit
.Lchild_fail_13:
    movq $283, %rdi
    jmp .Lchild_fail_exit
.Lchild_fail_14:
    movq $284, %rdi
    jmp .Lchild_fail_exit
.Lchild_fail_15:
    movq $285, %rdi
    jmp .Lchild_fail_exit

.section .data,"aw",@progbits
.ascii "child-ok"
.asciz "payload.bin"
.asciz "ring3.txt"
.asciz "childout"
.asciz "broken.aex"
.asciz "smoke.aex"
.space (0x180 - 60)
write_value:
.ascii "scoped"
.space (0x200 - (0x180 + 6))
bad_cap:
.ascii "payload.bin"
.zero 45
.long 11
.long 2
