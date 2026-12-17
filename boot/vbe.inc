/* VBE 2.0+ linear 32-bit direct-color framebuffer. All buffers are below 1 MiB.
   The handoff at 0x4f80 is published only after a successful mode set. */
vbe_init:
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    movl $0, 0x4f80
    movl $0x32454256, 0x2000  /* VBE2 request */
    movw $0x2000, %di
    movw $0x4f00, %ax
    call vbe_interrupt
    cmpw $0x004f, %ax
    jne vbe_done
    cmpl $0x41534556, 0x2000  /* VESA */
    jne vbe_done
    cmpw $0x0200, 0x2004
    jb vbe_done
    movw 0x2004, %ax
    movw %ax, vbe_version
    movw 0x200e, %ax
    movw %ax, vbe_list_offset
    movw 0x2010, %ax
    movw %ax, vbe_list_segment
    movw $0xffff, vbe_best
    movw $512, vbe_remaining
vbe_next:
    cmpw $0, vbe_remaining
    je vbe_choose
    decw vbe_remaining
    movw vbe_list_segment, %ax
    movw %ax, %fs
    movw vbe_list_offset, %si
    movw %fs:(%si), %cx
    cmpw $0xffff, %cx
    je vbe_choose
    addw $2, vbe_list_offset
    jc vbe_choose
    movw %cx, vbe_mode
    call vbe_query
    jc vbe_next
    /* Prefer 1024x768, otherwise the first usable mode. */
    cmpw $1024, 0x2212
    jne 1f
    cmpw $768, 0x2214
    jne 1f
    movw vbe_mode, %ax
    movw %ax, vbe_best
    jmp vbe_choose
1:  cmpw $0xffff, vbe_best
    jne vbe_next
    movw vbe_mode, %ax
    movw %ax, vbe_best
    jmp vbe_next
vbe_choose:
    cmpw $0xffff, vbe_best
    je vbe_done
    movw vbe_best, %ax
    movw %ax, vbe_mode
    call vbe_query
    jc vbe_done
    /* Save the validated fields before the mode-set call. */
    movl 0x2228, %eax
    movl %eax, 0x4f84
    movzwl vbe_pitch, %eax
    shrl $2, %eax
    movl %eax, 0x4f88
    movzwl 0x2212, %eax
    movl %eax, 0x4f8c
    movzwl 0x2214, %eax
    movl %eax, 0x4f90
    movzwl vbe_format, %eax
    movl %eax, 0x4f94
    movw vbe_best, %bx
    orw $0x4000, %bx
    movw $0x4f02, %ax
    call vbe_interrupt
    cmpw $0x004f, %ax
    jne vbe_done
    movl $0x42455641, 0x4f80  /* AVEB */
vbe_done:
    xorw %ax, %ax
    movw %ax, %ds
    movw %ax, %es
    ret

vbe_interrupt:
    pushw %ds
    pushw %es
    pushw %fs
    int $0x10
    popw %fs
    popw %es
    popw %ds
    cld
    ret

/* Query and validate a mode. Carry indicates an unsupported layout. */
vbe_query:
    xorw %ax, %ax
    movw %ax, %es
    movw $0x2200, %di
    movw vbe_mode, %cx
    movw $0x4f01, %ax
    call vbe_interrupt
    cmpw $0x004f, %ax
    jne vbe_invalid
    movw 0x2200, %ax
    andw $0x0091, %ax       /* supported, graphics, linear */
    cmpw $0x0091, %ax
    jne vbe_invalid
    cmpb $32, 0x2219
    jne vbe_invalid
    cmpb $6, 0x221b         /* direct color */
    jne vbe_invalid
    cmpl $0, 0x2228
    je vbe_invalid
    testl $0xfff, 0x2228
    jnz vbe_invalid
    cmpw $800, 0x2212
    jb vbe_invalid
    cmpw $1920, 0x2212
    ja vbe_invalid
    cmpw $600, 0x2214
    jb vbe_invalid
    cmpw $1200, 0x2214
    ja vbe_invalid
    movw 0x2210, %ax       /* VBE 2 pitch */
    movw $0x221f, %si      /* red mask size and position */
    cmpw $0x0300, vbe_version
    jb 2f
    cmpw $0, 0x2232        /* VBE 3 linear pitch */
    je 2f
    movw 0x2232, %ax
    movw $0x2236, %si      /* linear red mask */
2:  testw $3, %ax
    jnz vbe_invalid
    cmpw $16384, %ax
    ja vbe_invalid
    movw %ax, vbe_pitch
    movw 0x2212, %dx
    shlw $2, %dx
    cmpw %dx, %ax
    jb vbe_invalid
    cmpb $8, (%si)
    jne vbe_invalid
    cmpb $8, 2(%si)
    jne vbe_invalid
    cmpb $8, 4(%si)
    jne vbe_invalid
    cmpb $8, 3(%si)
    jne vbe_invalid
    cmpb $16, 1(%si)
    jne 3f
    cmpb $0, 5(%si)
    jne vbe_invalid
    movw $2, vbe_format    /* BGRX8 */
    clc
    ret
3:  cmpb $0, 1(%si)
    jne vbe_invalid
    cmpb $16, 5(%si)
    jne vbe_invalid
    movw $1, vbe_format    /* RGBX8 */
    clc
    ret
vbe_invalid:
    stc
    ret

.balign 2
vbe_version: .word 0
vbe_list_offset: .word 0
vbe_list_segment: .word 0
vbe_best: .word 0
vbe_mode: .word 0
vbe_remaining: .word 0
vbe_pitch: .word 0
vbe_format: .word 0
