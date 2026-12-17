/* AEX thread entry. Keep live x87 and all 128 bits of several XMM registers
   across timer preemption, migration and explicit syscalls. */
.code64
.section .text,"ax",@progbits
.global aether_fpu_probe
.type aether_fpu_probe,@function
aether_fpu_probe:
    subq $392, %rsp
    stmxcsr 20(%rsp)
    fnstcw 26(%rsp)
    cmpl $0x1f80, 20(%rsp)
    jne .Linitial_fail
    cmpw $0x037f, 26(%rsp)
    jne .Linitial_fail
    movq %xmm0, %rax
    orq %rax, %rax
    jne .Linitial_fail
    movq %xmm7, %rax
    orq %rax, %rax
    jne .Linitial_fail
    movq %xmm15, %rax
    orq %rax, %rax
    jne .Linitial_fail
    movhlps %xmm0, %xmm1
    movq %xmm1, %rax
    testq %rax, %rax
    jne .Linitial_fail
    movhlps %xmm7, %xmm1
    movq %xmm1, %rax
    testq %rax, %rax
    jne .Linitial_fail
    movhlps %xmm15, %xmm1
    movq %xmm1, %rax
    testq %rax, %rax
    jne .Linitial_fail
    /* Inspect legacy x87 pointer fields before executing an x87 operation. */
    fnstenv 88(%rsp)
    cmpl $0, 100(%rsp)
    jne .Linitial_fail
    cmpl $0, 108(%rsp)
    jne .Linitial_fail
    fldenv 88(%rsp)
    movq %mm0, %rax
    testq %rax, %rax
    jne .Linitial_fail
    movq %mm7, %rax
    testq %rax, %rax
    jne .Linitial_fail
    emms
    fninit
    movq 0(%rdi), %r9
    movq %r9, 0(%rsp)
    movl %r9d, %eax
    andl $3, %eax
    movl %eax, %ecx
    shll $13, %eax
    orl $0x1f80, %eax
    movl %eax, 16(%rsp)
    shll $10, %ecx
    orl $0x037f, %ecx
    movw %cx, 24(%rsp)
    ldmxcsr 16(%rsp)
    fldcw 24(%rsp)
    fildq 0(%rsp)
    .irp reg,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
    leaq \reg(%r9), %r10
    movq %r10, %xmm\reg
    punpcklqdq %xmm\reg, %xmm\reg
    .endr
    movq 8(%rdi), %rsi
    movq 16(%rdi), %rdx
    lock incl (%rsi)
.Lbarrier:
    cmpl $0, (%rdx)
    jne .Lsyscalls
    pause
    jmp .Lbarrier
.Lsyscalls:
    movl $256, %r8d
.Lyield:
    movl $2, %eax
    int $0x80
    decl %r8d
    jnz .Lyield
    .irp reg,0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
    movdqu %xmm\reg, (128+16*\reg)(%rsp)
    .endr
    fistpq 8(%rsp)
    stmxcsr 28(%rsp)
    fnstcw 80(%rsp)
    xorl %edx, %edx
    movq 0(%rsp), %r9
    cmpq %r9, 8(%rsp)
    jne .Lfailed
    leaq 128(%rsp), %r10
    movl $16, %r11d
.Lcheck_xmm:
    cmpq %r9, 0(%r10)
    jne .Lfailed
    cmpq %r9, 8(%r10)
    jne .Lfailed
    incq %r9
    addq $16, %r10
    decl %r11d
    jnz .Lcheck_xmm
    movl 16(%rsp), %eax
    cmpl %eax, 28(%rsp)
    jne .Lfailed
    movw 24(%rsp), %ax
    cmpw %ax, 80(%rsp)
    jne .Lfailed
    jmp .Lrestore
.Lfailed:
    movl $1, %edx
.Lrestore:
    ldmxcsr 20(%rsp)
    fldcw 26(%rsp)
    movl %edx, %eax
    addq $392, %rsp
    ret
.Linitial_fail:
    movl $2, %eax
    addq $392, %rsp
    ret
.size aether_fpu_probe, .-aether_fpu_probe
.section .note.GNU-stack,"",@progbits
