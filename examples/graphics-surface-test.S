.code64
.section .text,"ax",@progbits
.global _start
_start:
    /* Reject a zero-sized surface before allocating the valid one. */
    movq $16, %rax
    xorq %rdi, %rdi
    movq $48, %rsi
    int $0x80
    cmpq $-22, %rax
    jne .Lfail

    movq $16, %rax
    movq $641, %rdi
    movq $48, %rsi
    int $0x80
    cmpq $-7, %rax
    jne .Lfail

    movq $16, %rax
    movq $64, %rdi
    movq $48, %rsi
    int $0x80
    testq %rax, %rax
    jle .Lfail
    movq %rax, %r12

    movq $16, %rax
    movq $1, %rdi
    movq $1, %rsi
    int $0x80
    cmpq $-16, %rax
    jne .Lfail

    /* Build four quadrants: opaque red/green, half-alpha blue, transparent. */
    movabsq $0x0000000100050000 + (pixel_buffer - data_start), %r15
    xorl %ebx, %ebx
.Lrow:
    xorl %r13d, %r13d
.Lcolumn:
    cmpl $24, %ebx
    jae .Lbottom
    cmpl $32, %r13d
    jae .Lgreen
    movl $0xffff0000, %eax
    jmp .Lstore
.Lgreen:
    movl $0xff00ff00, %eax
    jmp .Lstore
.Lbottom:
    cmpl $32, %r13d
    jae .Ltransparent
    movl $0x800000ff, %eax
    jmp .Lstore
.Ltransparent:
    xorl %eax, %eax
.Lstore:
    movl %eax, (%r15)
    addq $4, %r15
    incl %r13d
    cmpl $64, %r13d
    jb .Lcolumn
    incl %ebx
    cmpl $48, %ebx
    jb .Lrow

    movq $17, %rax
    movq %r12, %rdi
    xorq %rsi, %rsi
    movabsq $0x0000000100050000 + (pixel_buffer - data_start), %rdx
    movq $12288, %r10
    int $0x80
    cmpq $12288, %rax
    jne .Lfail

    movq $17, %rax
    leaq 1(%r12), %rdi
    xorq %rsi, %rsi
    movabsq $0x0000000100050000 + (pixel_buffer - data_start), %rdx
    movq $4, %r10
    int $0x80
    cmpq $-9, %rax
    jne .Lfail

    movq $17, %rax
    movq %r12, %rdi
    xorq %rsi, %rsi
    movabsq $0x0000000100050000 + (pixel_buffer - data_start), %rdx
    movq $65540, %r10
    int $0x80
    cmpq $-7, %rax
    jne .Lfail

    movq $17, %rax
    movq %r12, %rdi
    xorq %rsi, %rsi
    movabsq $0x0000000100090000, %rdx
    movq $4, %r10
    int $0x80
    cmpq $-14, %rax
    jne .Lfail

    movq $18, %rax
    movq %r12, %rdi
    movq $100, %rsi
    movq $120, %rdx
    int $0x80
    testq %rax, %rax
    jne .Lfail

    movq $1, %rax
    movabsq $0x0000000100050000 + (presented - data_start), %rdi
    movq $(presented_end - presented), %rsi
    int $0x80

    /* Foreground input is initially empty, then receives translated PS/2 keys. */
    movq $20, %rax
    int $0x80
    cmpq $-11, %rax
    jne .Lfail
.Linput_wait:
    movq $20, %rax
    int $0x80
    cmpq $-11, %rax
    je .Linput_yield
    cmpq $-13, %rax
    jne .Linput_received
    movq $1, %rax
    movabsq $0x0000000100050000 + (background_denied - data_start), %rdi
    movq $(background_denied_end - background_denied), %rsi
    int $0x80
.Lbackground_wait:
    movq $20, %rax
    int $0x80
    cmpq $-11, %rax
    je .Lbackground_yield
    cmpq $-13, %rax
    je .Lbackground_yield
    jmp .Linput_received
.Lbackground_yield:
    movq $2, %rax
    int $0x80
    jmp .Lbackground_wait
.Linput_yield:
    movq $2, %rax
    int $0x80
    jmp .Linput_wait
.Linput_received:
    cmpq $'x', %rax
    jne .Lfail
    movq $1, %rax
    movabsq $0x0000000100050000 + (input_received - data_start), %rdi
    movq $(input_received_end - input_received), %rsi
    int $0x80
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
.ascii "AETHER GRAPHICS SURFACE PRESENTED\n"
presented_end:
failed:
.ascii "AETHER GRAPHICS SURFACE TEST FAILED\n"
failed_end:
input_received:
.ascii "AETHER GRAPHICS KEY x RECEIVED\n"
input_received_end:
background_denied:
.ascii "AETHER BACKGROUND INPUT DENIED\n"
background_denied_end:
.balign 16
pixel_buffer:
.skip 12288, 0
data_end:
