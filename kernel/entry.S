.code64
.section .text.entry
.global _start
.type _start,@function
_start:
    cli
    /* Keep the firmware's boot-info pointer while clearing every BSS object,
       including the stack that will be selected below. */
    movq %rdi, %r12
    /* UEFI and BIOS enter with different selectors; establish our own flat GDT. */
    subq $16, %rsp
    movw $(aether_gdt_end - aether_gdt_start - 1), (%rsp)
    leaq aether_gdt_start(%rip), %rax
    movq %rax, 2(%rsp)
    lgdt (%rsp)
    addq $16, %rsp
    pushq $0x08
    leaq .Lkernel_cs_loaded(%rip), %rax
    pushq %rax
    lretq
.Lkernel_cs_loaded:
    movw $0x10, %ax
    movw %ax, %ds
    movw %ax, %es
    movw %ax, %ss
    xorw %ax, %ax
    movw %ax, %fs
    movw %ax, %gs
    cld
    leaq __bss_start(%rip), %rdi
    leaq __bss_end(%rip), %rcx
    subq %rdi, %rcx
    xorl %eax, %eax
    rep stosb
    lea stack_top(%rip), %rsp
    andq $-16, %rsp
    movq %r12, %rdi
    call kernel_main
1:  hlt
    jmp 1b
.size _start, .-_start

.section .data
.balign 8
.global aether_gdt_start
aether_gdt_start:
    .quad 0
    .quad 0x00af9a000000ffff
    .quad 0x00cf92000000ffff
.global aether_tss_descriptor
aether_tss_descriptor:
    .quad 0
    .quad 0
    /* User code/data descriptors use selectors 0x2b and 0x33 (RPL 3). */
    .quad 0x00affa000000ffff
    .quad 0x00cff2000000ffff
.global aether_gdt_end
aether_gdt_end:

.section .aether.header,"a",@progbits
.balign 16
.global aether_kernel_image_header
aether_kernel_image_header:
    .quad 0x4e52454b48544541
    .long 1
    .long 56
    .long 1
    .long 0
    .quad 0
    .quad 0
    .quad 0
    .long 0
    .long 0

.section .bss
.balign 16
.global aether_double_fault_stack_bottom
aether_double_fault_stack_bottom:
    .skip 16384
.global aether_double_fault_stack_top
aether_double_fault_stack_top:
.align 16
stack_bottom:
    .skip 16384
.global kernel_stack_top
kernel_stack_top:
stack_top:
.balign 16
.global aether_ring3_stack_bottom
aether_ring3_stack_bottom:
    .skip 16384
.global aether_ring3_stack_top
aether_ring3_stack_top:
