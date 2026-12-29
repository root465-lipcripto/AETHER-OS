.code64
.section .text,"ax",@progbits
.global _start
_start:
    movq $16, %rax
    movq $16, %rdi
    movq $16, %rsi
    int $0x80
    testq %rax, %rax
    jle .Lfail
    movq %rax, %r12

    movabsq $0x0000000100050000 + (pixels - data_start), %r13
    movl $256, %ecx
.Lfill:
    movl $0xffffff00, (%r13)
    addq $4, %r13
    loop .Lfill

    movq $17, %rax
    movq %r12, %rdi
    xorq %rsi, %rsi
    movabsq $0x0000000100050000 + (pixels - data_start), %rdx
    movq $1024, %r10
    int $0x80
    cmpq $1024, %rax
    jne .Lfail

    movq $18, %rax
    movq %r12, %rdi
    movq $300, %rsi
    movq $120, %rdx
    int $0x80
    testq %rax, %rax
    jne .Lfail

    movq $1, %rax
    movabsq $0x0000000100050000 + (presented - data_start), %rdi
    movq $(presented_end - presented), %rsi
    int $0x80

    movabsq $0x0000000100050000 + (mouse_event - data_start), %r13
    movq $21, %rax
    movq %r13, %rdi
    int $0x80
    cmpq $-11, %rax
    jne .Lfail
    movq $1, %rax
    movabsq $0x0000000100050000 + (mouse_ready - data_start), %rdi
    movq $(mouse_ready_end - mouse_ready), %rsi
    int $0x80

.Lmouse_move_wait:
    movq $21, %rax
    movq %r13, %rdi
    int $0x80
    cmpq $-11, %rax
    je .Lmouse_move_yield
    cmpq $1, %rax
    jne .Lfail
    movswq (%r13), %rax
    testq %rax, %rax
    jle .Lmouse_move_yield
    movq $1, %rax
    movabsq $0x0000000100050000 + (mouse_move - data_start), %rdi
    movq $(mouse_move_end - mouse_move), %rsi
    int $0x80
    jmp .Lmouse_button_wait
.Lmouse_move_yield:
    movq $2, %rax
    int $0x80
    jmp .Lmouse_move_wait

.Lmouse_button_wait:
    movq $21, %rax
    movq %r13, %rdi
    int $0x80
    cmpq $-11, %rax
    je .Lmouse_button_yield
    cmpq $1, %rax
    jne .Lfail
    testb $1, 4(%r13)
    jz .Lmouse_button_yield
    movq $1, %rax
    movabsq $0x0000000100050000 + (mouse_left - data_start), %rdi
    movq $(mouse_left_end - mouse_left), %rsi
    int $0x80
    jmp .Lmouse_wheel_wait
.Lmouse_button_yield:
    movq $2, %rax
    int $0x80
    jmp .Lmouse_button_wait

.Lmouse_wheel_wait:
    movq $21, %rax
    movq %r13, %rdi
    int $0x80
    cmpq $-11, %rax
    je .Lmouse_wheel_yield
    cmpq $1, %rax
    jne .Lfail
    cmpb $1, 5(%r13)
    jne .Lmouse_wheel_yield
    movq $1, %rax
    movabsq $0x0000000100050000 + (mouse_wheel - data_start), %rdi
    movq $(mouse_wheel_end - mouse_wheel), %rsi
    int $0x80
    jmp .Lwindow_open
.Lmouse_wheel_yield:
    movq $2, %rax
    int $0x80
    jmp .Lmouse_wheel_wait

.Lwindow_open:
    pause
    jmp .Lwindow_open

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
presented:
.ascii "AETHER SECOND GRAPHICS SURFACE PRESENTED\n"
presented_end:
mouse_ready:
.ascii "AETHER OVERLAY MOUSE READY\n"
mouse_ready_end:
mouse_move:
.ascii "AETHER OVERLAY MOUSE MOVE RECEIVED\n"
mouse_move_end:
mouse_left:
.ascii "AETHER OVERLAY MOUSE LEFT RECEIVED\n"
mouse_left_end:
mouse_wheel:
.ascii "AETHER OVERLAY MOUSE WHEEL-UP RECEIVED\n"
mouse_wheel_end:
failed:
.ascii "AETHER OVERLAY GRAPHICS TEST FAILED\n"
failed_end:
.balign 16
pixels:
.skip 1024, 0
mouse_event:
.skip 8, 0
