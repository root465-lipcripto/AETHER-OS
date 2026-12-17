#ifndef AETHER_KERNEL_TASK_H
#define AETHER_KERNEL_TASK_H

#include <stdbool.h>
#include <stdint.h>
#include "interrupts.h"
#include "vm.h"

bool aether_task_prepare(void);
bool aether_task_load_aex(const char *name);
bool aether_task_start_loaded(void);
void aether_task_set_preemption(bool enabled);
void aether_task_set_user_interrupts(bool enabled);
struct aether_exception_frame *aether_task_timer_tick(
    struct aether_exception_frame *frame);
void aether_task_console_input_ready(void);
void aether_task_net_input_ready(void);
bool aether_task_storage_ready(void);
uint64_t aether_task_graphics_input_owner(void);
struct aether_exception_frame *aether_task_idle_wake(
    struct aether_exception_frame *frame);
struct aether_exception_frame *aether_task_dispatch(
    struct aether_exception_frame *frame);
/* Called with the kernel lock held for a fault in a scheduled user task. */
struct aether_exception_frame *aether_task_fault(struct aether_exception_frame *frame);
bool aether_task_active(void);
bool aether_task_test_passed(void);
bool aether_task_executable_passed(void);
bool aether_task_session_finished(void);
uint64_t aether_task_ipc_block_count(void);
uint64_t aether_task_ipc_wake_count(void);
uint64_t aether_task_user_cpu_mask(void);
uint32_t aether_task_peak_running(void);
uint32_t aether_task_remote_terminations(void);
uint64_t aether_task_executable_diagnostic(void);
uint64_t aether_task_first_bad_exit(void);
const struct aether_vm_space *aether_task_address_space(void);
uintptr_t aether_task_kernel_stack_top(void);
uint64_t aether_task_first_entry(void);
uint64_t aether_task_first_user_stack(void);
/* Called by the entry/return assembly while kernel code uses integer registers only. */
void aether_task_fpu_save(const struct aether_exception_frame *frame);
void aether_task_fpu_restore(const struct aether_exception_frame *frame);
void aether_task_fpu_restore_initial(void);
void aether_task_tls_restore(const struct aether_exception_frame *frame);
void aether_task_tls_restore_initial(void);

#endif
