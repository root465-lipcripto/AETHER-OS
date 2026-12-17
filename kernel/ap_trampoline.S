/* Copied to a firmware-reserved page below 1 MiB. All references before
   entering C are relative to the start of that page. The following page
   holds the mailbox and is never executable. */
.section .text.ap_trampoline,"ax",@progbits
.code16
.global aether_ap_trampoline_start, aether_ap_trampoline_end
.global aether_ap_protected, aether_ap_long
aether_ap_trampoline_start:
    cli
    cld
    movw %cs, %ax
    movw %ax, %ds
    movw %ax, %ss
    xorl %ebx, %ebx
    movw %cs, %bx
    shll $4, %ebx
    lgdtl %cs:0x240
    movl %cr0, %eax
    orl $1, %eax
    movl %eax, %cr0
    ljmpl *%cs:0x248

.code32
aether_ap_protected:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movl %cr4, %eax
    andl $~((1 << 7) | (1 << 17)), %eax /* No global translations or PCIDs. */
    orl $0x20, %eax
    movl %eax, %cr4
    movl 0x1000(%ebx), %eax
    movl %eax, %cr3
    movl $0xc0000080, %ecx
    rdmsr
    orl $0x900, %eax /* LME and NXE */
    wrmsr
    movl %cr0, %eax
    orl $0x80010000, %eax /* paging and write protection */
    movl %eax, %cr0
    ljmp *0x250(%ebx)

.code64
aether_ap_long:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    xorw %ax, %ax
    movw %ax, %fs
    movw %ax, %gs
    movq 0x1008(%rbx), %rsp
    andq $-16, %rsp
    movq 0x1018(%rbx), %rdi
    movq 0x1010(%rbx), %rax
    call *%rax
1:  cli
    hlt
    jmp 1b

/* Patched by the bootstrap CPU before the page becomes executable. */
.org aether_ap_trampoline_start + 0x240
    .word 31
    .long 0 /* GDT physical base */
.org aether_ap_trampoline_start + 0x248
    .long 0 /* protected-mode entry */
    .word 0x08
.org aether_ap_trampoline_start + 0x250
    .long 0 /* long-mode entry */
    .word 0x18
.org aether_ap_trampoline_start + 0x260
    .quad 0
    .quad 0x00cf9b000000ffff /* 32-bit code */
    .quad 0x00cf93000000ffff /* data */
    .quad 0x00af9b000000ffff /* 64-bit code */
aether_ap_trampoline_end:

.section .text.ap_fault,"ax",@progbits
.code64
.global aether_ap_fault_halt
.type aether_ap_fault_halt,@function
aether_ap_fault_halt:
    cli
1:  hlt
    jmp 1b
.size aether_ap_fault_halt, .-aether_ap_fault_halt

/* APs currently handle only their local timer and the spurious vector.
   Save every general register because the interrupt can arrive at any point. */
.section .text.ap_irq,"ax",@progbits
.global aether_ap_timer_irq
.type aether_ap_timer_irq,@function
aether_ap_timer_irq:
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
    movq %rsp, %r12
    andq $-16, %rsp
    call aether_smp_timer_dispatch
    movq %r12, %rsp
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
    iretq
.size aether_ap_timer_irq, .-aether_ap_timer_irq

.global aether_ap_spurious_irq
.type aether_ap_spurious_irq,@function
aether_ap_spurious_irq:
    iretq /* Spurious interrupts require no EOI. */
.size aether_ap_spurious_irq, .-aether_ap_spurious_irq

/* Load the AP's private GDT and TSS, then return on the same stack. */
.global aether_ap_load_gdt
.type aether_ap_load_gdt,@function
aether_ap_load_gdt:
    lgdt (%rdi)
    pushq $0x08
    leaq 1f(%rip), %rax
    pushq %rax
    lretq
1:  movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    movw $0x18, %ax
    ltr %ax
    ret
.size aether_ap_load_gdt, .-aether_ap_load_gdt

/* Software-only test gate on IST1. Preserve the interrupted registers.
   The mailbox's ist_pointer is at GS:0 -> self + 56. */
.global aether_ap_ist_test_irq
.type aether_ap_ist_test_irq,@function
aether_ap_ist_test_irq:
    pushq %rax
    pushq %rdx
    movq %gs:0, %rax
    movq %rsp, %rdx
    movq %rdx, 56(%rax)
    popq %rdx
    popq %rax
    iretq
.size aether_ap_ist_test_irq, .-aether_ap_ist_test_irq
.section .note.GNU-stack,"",@progbits
