.code64
.section .text.exceptions,"ax",@progbits

.extern aether_exception_dispatch
.extern aether_syscall_dispatch
.extern aether_interrupt_dispatch
.extern aether_ring3_saved_rsp
.extern aether_kernel_lock
.extern aether_kernel_unlock
.extern aether_smp_cpu_index
.extern aether_tlb_interrupt
.extern aether_task_fpu_save
.extern aether_task_fpu_restore
.extern aether_task_fpu_restore_initial
.extern aether_task_tls_restore
.extern aether_task_tls_restore_initial

.macro AETHER_ISR_NO_ERROR vector
.global aether_isr_\vector
.type aether_isr_\vector,@function
aether_isr_\vector:
    pushq $0
    pushq $\vector
    jmp aether_exception_common
.size aether_isr_\vector, .-aether_isr_\vector
.endm

.macro AETHER_ISR_ERROR vector
.global aether_isr_\vector
.type aether_isr_\vector,@function
aether_isr_\vector:
    pushq $\vector
    jmp aether_exception_common
.size aether_isr_\vector, .-aether_isr_\vector
.endm

AETHER_ISR_NO_ERROR 0
AETHER_ISR_NO_ERROR 1
AETHER_ISR_NO_ERROR 2
AETHER_ISR_NO_ERROR 3
AETHER_ISR_NO_ERROR 4
AETHER_ISR_NO_ERROR 5
AETHER_ISR_NO_ERROR 6
AETHER_ISR_NO_ERROR 7
AETHER_ISR_ERROR 8
AETHER_ISR_NO_ERROR 9
AETHER_ISR_ERROR 10
AETHER_ISR_ERROR 11
AETHER_ISR_ERROR 12
AETHER_ISR_ERROR 13
AETHER_ISR_ERROR 14
AETHER_ISR_NO_ERROR 15
AETHER_ISR_NO_ERROR 16
AETHER_ISR_ERROR 17
AETHER_ISR_NO_ERROR 18
AETHER_ISR_NO_ERROR 19
AETHER_ISR_NO_ERROR 20
AETHER_ISR_ERROR 21
AETHER_ISR_NO_ERROR 22
AETHER_ISR_NO_ERROR 23
AETHER_ISR_NO_ERROR 24
AETHER_ISR_NO_ERROR 25
AETHER_ISR_NO_ERROR 26
AETHER_ISR_NO_ERROR 27
AETHER_ISR_NO_ERROR 28
AETHER_ISR_ERROR 29
AETHER_ISR_ERROR 30
AETHER_ISR_NO_ERROR 31

.global aether_timer_irq
.type aether_timer_irq,@function
aether_timer_irq:
    pushq $0
    pushq $32
    jmp aether_irq_common
.size aether_timer_irq, .-aether_timer_irq

.global aether_uart_irq
.type aether_uart_irq,@function
aether_uart_irq:
    pushq $0
    pushq $36
    jmp aether_irq_common
.size aether_uart_irq, .-aether_uart_irq

.global aether_keyboard_irq
.type aether_keyboard_irq,@function
aether_keyboard_irq:
    pushq $0
    pushq $33
    jmp aether_irq_common
.size aether_keyboard_irq, .-aether_keyboard_irq

.global aether_mouse_irq
.type aether_mouse_irq,@function
aether_mouse_irq:
    pushq $0
    pushq $44
    jmp aether_irq_common
.size aether_mouse_irq, .-aether_mouse_irq

.global aether_lapic_timer_irq
.type aether_lapic_timer_irq,@function
aether_lapic_timer_irq:
    pushq $0
    pushq $48
    jmp aether_irq_common
.size aether_lapic_timer_irq, .-aether_lapic_timer_irq

.global aether_tlb_irq
.type aether_tlb_irq,@function
aether_tlb_irq:
    pushq $0
    pushq $50
    jmp aether_irq_common
.size aether_tlb_irq, .-aether_tlb_irq

.global aether_virtio_net_irq
.type aether_virtio_net_irq,@function
aether_virtio_net_irq:
    pushq $0
    pushq $96
    jmp aether_irq_common
.size aether_virtio_net_irq, .-aether_virtio_net_irq

.global aether_virtio_blk_irq
.type aether_virtio_blk_irq,@function
aether_virtio_blk_irq:
    pushq $0
    pushq $97
    jmp aether_irq_common
.size aether_virtio_blk_irq, .-aether_virtio_blk_irq

.global aether_nvme_irq
.type aether_nvme_irq,@function
aether_nvme_irq:
    pushq $0
    pushq $98
    jmp aether_irq_common
.size aether_nvme_irq, .-aether_nvme_irq

.global aether_xhci_irq
.type aether_xhci_irq,@function
aether_xhci_irq:
    pushq $0
    pushq $99
    jmp aether_irq_common
.size aether_xhci_irq, .-aether_xhci_irq

.global aether_lapic_spurious_irq
.type aether_lapic_spurious_irq,@function
aether_lapic_spurious_irq:
    pushq $0
    pushq $255
    jmp aether_irq_common
.size aether_lapic_spurious_irq, .-aether_lapic_spurious_irq

.global aether_exception_common
.type aether_exception_common,@function
aether_exception_common:
    cld
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, %rdi
    movq %rsp, %rbx
    andq $-16, %rsp
    call aether_task_fpu_save
    movq %rbx, %rdi
    call aether_exception_dispatch
    movq %rbx, %rsp
    testq %rax, %rax
    jnz aether_locked_return
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rbp
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    addq $16, %rsp
    iretq
1:
    cli
    hlt
    jmp 1b
.size aether_exception_common, .-aether_exception_common

/* IRQ0 enters through the same normalized frame and may return another task. */
.global aether_irq_common
.type aether_irq_common,@function
aether_irq_common:
    cld
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, %rbx
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    cmpq $50, 120(%rbx)
    je .Ltlb_interrupt
    movq %rbx, %rdi
    andq $-16, %rsp
    call aether_kernel_lock
    movq %rbx, %rdi
    call aether_task_fpu_save
    movq %rbx, %rdi
    call aether_interrupt_dispatch
    jmp aether_locked_return
.Ltlb_interrupt:
    /* Shootdowns must work even when another CPU owns the kernel lock. */
    andq $-16, %rsp
    call aether_tlb_interrupt
    movq %rbx, %rax
    jmp .Lrestore_frame
.global aether_locked_return
aether_locked_return:
    testq %rax, %rax
    jz .Llocked_abort
    movq %rax, %r12
    movq %rax, %rdi
    andq $-16, %rsp
    call aether_task_fpu_restore
    movq %r12, %rsp
    andq $-16, %rsp
    call aether_kernel_unlock
    movq %r12, %rsp
    jmp .Lrestore_at_rsp
.Lrestore_frame:
    movq %rax, %rsp
.Lrestore_at_rsp:
    testb $3, 144(%rsp)
    jz 1f
    movw $0x33, %ax
    movw %ax, %ds
    movw %ax, %es
    xorw %ax, %ax
    movw %ax, %fs
    movw %ax, %gs
    /* Restore FS base after loading the null selector. */
    movq %rsp, %rbx
    movq %rsp, %rdi
    andq $-16, %rsp
    call aether_task_tls_restore
    movq %rbx, %rsp
1:
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rbp
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    addq $16, %rsp
    iretq
.Llocked_abort:
    call aether_kernel_unlock
    call aether_smp_cpu_index
    testl %eax, %eax
    jnz .Lsecondary_halt
    jmp aether_ring3_abort
.Lsecondary_halt:
    cli
    hlt
    jmp .Lsecondary_halt
.size aether_irq_common, .-aether_irq_common

/* int 0x80 saves the same frame layout as exceptions and returns with IRETQ. */
.global aether_syscall_gate
.type aether_syscall_gate,@function
aether_syscall_gate:
    pushq $0
    pushq $128
    cld
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, %rbx
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movq %rbx, %rdi
    andq $-16, %rsp
    call aether_kernel_lock
    movq %rbx, %rdi
    call aether_task_fpu_save
    movq %rbx, %rdi
    call aether_syscall_dispatch
    jmp aether_locked_return
.size aether_syscall_gate, .-aether_syscall_gate

/* Save the kernel continuation, then enter a single CPL3 test image. */
.global aether_enter_ring3
.type aether_enter_ring3,@function
aether_enter_ring3:
    pushq %rbp
    pushq %rbx
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    movq %rsp, aether_ring3_saved_rsp(%rip)
    movq %rdi, %r12
    movq %rsi, %r13
    movq %rdx, %r14
    movq %rcx, %r15
    xorw %ax, %ax
    movw %ax, %fs
    subq $8, %rsp
    call aether_task_fpu_restore_initial
    call aether_task_tls_restore_initial
    addq $8, %rsp
    movq %r12, %r8
    movq %r13, %r9
    movq %r14, %r12
    movq %r15, %r10
    movw $0x33, %ax
    movw %ax, %ds
    movw %ax, %es
    xorw %ax, %ax
    movw %ax, %gs
    pushq $0x33
    pushq %r9
    pushq %r10
    pushq $0x2b
    pushq %r8
    iretq
.size aether_enter_ring3, .-aether_enter_ring3

/* Called on the dedicated TSS.RSP0 stack after a user fault or bad syscall. */
.global aether_ring3_abort
.type aether_ring3_abort,@function
aether_ring3_abort:
    cli
    movq aether_ring3_saved_rsp(%rip), %rsp
    testq %rsp, %rsp
    jz 1f
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    xorw %ax, %ax
    movw %ax, %fs
    movw %ax, %gs
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %rbx
    popq %rbp
    xorq %rax, %rax
    ret
1:  hlt
    jmp 1b
.size aether_ring3_abort, .-aether_ring3_abort

.section .rodata.exceptions,"a",@progbits
.balign 4
.global aether_exception_link_addresses
aether_exception_link_addresses:
.macro AETHER_ISR_ADDRESS vector
    .quad aether_isr_\vector
.endm
AETHER_ISR_ADDRESS 0
AETHER_ISR_ADDRESS 1
AETHER_ISR_ADDRESS 2
AETHER_ISR_ADDRESS 3
AETHER_ISR_ADDRESS 4
AETHER_ISR_ADDRESS 5
AETHER_ISR_ADDRESS 6
AETHER_ISR_ADDRESS 7
AETHER_ISR_ADDRESS 8
AETHER_ISR_ADDRESS 9
AETHER_ISR_ADDRESS 10
AETHER_ISR_ADDRESS 11
AETHER_ISR_ADDRESS 12
AETHER_ISR_ADDRESS 13
AETHER_ISR_ADDRESS 14
AETHER_ISR_ADDRESS 15
AETHER_ISR_ADDRESS 16
AETHER_ISR_ADDRESS 17
AETHER_ISR_ADDRESS 18
AETHER_ISR_ADDRESS 19
AETHER_ISR_ADDRESS 20
AETHER_ISR_ADDRESS 21
AETHER_ISR_ADDRESS 22
AETHER_ISR_ADDRESS 23
AETHER_ISR_ADDRESS 24
AETHER_ISR_ADDRESS 25
AETHER_ISR_ADDRESS 26
AETHER_ISR_ADDRESS 27
AETHER_ISR_ADDRESS 28
AETHER_ISR_ADDRESS 29
AETHER_ISR_ADDRESS 30
AETHER_ISR_ADDRESS 31
.quad aether_timer_irq

.section .rodata.exceptions,"a",@progbits
.balign 8
.global aether_syscall_link_address
aether_syscall_link_address:
    .quad aether_syscall_gate

.global aether_uart_link_address
aether_uart_link_address:
    .quad aether_uart_irq

.global aether_keyboard_link_address
aether_keyboard_link_address:
    .quad aether_keyboard_irq

.global aether_mouse_link_address
aether_mouse_link_address:
    .quad aether_mouse_irq

.global aether_lapic_link_addresses
aether_lapic_link_addresses:
    .quad aether_lapic_timer_irq
    .quad aether_lapic_spurious_irq
    .quad aether_tlb_irq

.global aether_virtio_net_link_address
aether_virtio_net_link_address:
    .quad aether_virtio_net_irq

.global aether_virtio_blk_link_address
aether_virtio_blk_link_address:
    .quad aether_virtio_blk_irq

.global aether_nvme_link_address
aether_nvme_link_address:
    .quad aether_nvme_irq

.global aether_xhci_link_address
aether_xhci_link_address:
    .quad aether_xhci_irq
