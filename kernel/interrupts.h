#ifndef AETHER_KERNEL_INTERRUPTS_H
#define AETHER_KERNEL_INTERRUPTS_H

#include <stdint.h>

#define AETHER_KERNEL_LINK_BASE UINT64_C(0x100000)

struct aether_exception_frame {
    uint64_t r15;
    uint64_t r14;
    uint64_t r13;
    uint64_t r12;
    uint64_t r11;
    uint64_t r10;
    uint64_t r9;
    uint64_t r8;
    uint64_t rbp;
    uint64_t rdi;
    uint64_t rsi;
    uint64_t rdx;
    uint64_t rcx;
    uint64_t rbx;
    uint64_t rax;
    uint64_t vector;
    uint64_t error_code;
    uint64_t rip;
    uint64_t cs;
    uint64_t rflags;
    uint64_t user_rsp;
    uint64_t user_ss;
};

void aether_install_exceptions(void);
uint64_t aether_exception_dispatch(struct aether_exception_frame *frame);
uint64_t aether_syscall_dispatch(struct aether_exception_frame *frame);
uint64_t aether_interrupt_dispatch(struct aether_exception_frame *frame);
uint64_t aether_enter_ring3(uint64_t entry, uint64_t user_stack,
                           uint64_t user_r12, uint64_t user_rflags);
void aether_ring3_abort(void);

#endif
