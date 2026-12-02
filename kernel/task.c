#include "task.h"
#include "memory.h"
#include "syscall.h"
#include <stddef.h>

#define TASK_COUNT 2u
#define TASK_KERNEL_STACK_SIZE 8192u
#define TASK_HANDLE_SENDER UINT64_C(0xa37e00010001)
#define TASK_HANDLE_RECEIVER UINT64_C(0xa37e00010002)
#define TASK_CODE_VA (AETHER_VM_USER_BASE + UINT64_C(0x1000))
#define TASK_STACK_VA (AETHER_VM_USER_BASE + UINT64_C(0x4000))

enum task_state { TASK_UNUSED, TASK_READY, TASK_RUNNING, TASK_DEAD };

struct task_mailbox {
    uint8_t bytes[AETHER_SYSCALL_MAX_MESSAGE];
    uint32_t length;
    bool full;
};

struct task_control {
    struct aether_vm_space space;
    uint64_t code_page;
    uint64_t stack_page;
    uint64_t handle;
    uint64_t peer_handle;
    uint64_t entry;
    uint64_t user_stack;
    uint8_t kernel_stack[TASK_KERNEL_STACK_SIZE] __attribute__((aligned(16)));
    struct aether_exception_frame *saved_frame;
    struct task_mailbox mailbox;
    enum task_state state;
};

static struct task_control tasks[TASK_COUNT];
static int32_t current_task = -1;
static uint32_t task_switches;
static bool prepared;
static bool passed;
static bool cleanup_succeeded;

extern uint8_t aether_task_sender[];
extern uint8_t aether_task_receiver[];
extern uint8_t aether_task_code_end[];

static void clear_bytes(void *target, size_t length) {
    uint8_t *bytes = target;
    for (size_t i = 0; i < length; ++i) bytes[i] = 0;
}

static bool user_range(struct task_control *task, uint64_t address,
                       uint64_t length, bool write_access) {
    if (length == 0) return true;
    if (address < AETHER_VM_USER_BASE || address >= AETHER_VM_USER_LIMIT ||
        length > AETHER_VM_USER_LIMIT - address) return false;
    uint64_t end = address + length;
    for (uint64_t cursor = address; cursor < end;) {
        uint64_t flags = 0;
        if (!aether_vm_space_translate(&task->space, cursor, 0, &flags) ||
            (flags & AETHER_VM_USER) == 0 ||
            (write_access && (flags & AETHER_VM_WRITE) == 0)) return false;
        uint64_t next = (cursor & ~(AETHER_VM_PAGE_SIZE - 1u)) +
                        AETHER_VM_PAGE_SIZE;
        cursor = next < end ? next : end;
    }
    return true;
}

static bool cleanup_task(struct task_control *task) {
    if (task->space.root_physical && !aether_vm_space_destroy(&task->space))
        return false;
    if (task->code_page) {
        if (!aether_page_free(task->code_page)) return false;
        task->code_page = 0;
    }
    if (task->stack_page) {
        if (!aether_page_free(task->stack_page)) return false;
        task->stack_page = 0;
    }
    return true;
}

static bool create_task(struct task_control *task, uint64_t handle,
                        uint64_t peer, uint64_t entry_offset) {
    task->handle = handle;
    task->peer_handle = peer;
    task->code_page = aether_page_alloc();
    task->stack_page = aether_page_alloc();
    if (!task->code_page || !task->stack_page ||
        !aether_vm_space_create(&task->space)) return false;
    size_t code_size = (size_t)(aether_task_code_end - aether_task_sender);
    if (code_size == 0 || code_size > AETHER_VM_PAGE_SIZE ||
        entry_offset >= code_size) return false;
    const uint8_t *source = aether_task_sender;
    uint8_t *code = (uint8_t *)(uintptr_t)task->code_page;
    for (size_t i = 0; i < code_size; ++i) code[i] = source[i];
    uint8_t *user_stack = (uint8_t *)(uintptr_t)task->stack_page;
    clear_bytes(user_stack, AETHER_VM_PAGE_SIZE);
    if (handle == TASK_HANDLE_SENDER)
        *(uint64_t *)(uintptr_t)(user_stack + 0x100u) = UINT64_C(0x4145544845522d31);
    else
        *(uint64_t *)(uintptr_t)(user_stack + 0x108u) = UINT64_C(0x41434b2d41455448);

    if (!aether_vm_space_region_add(&task->space, TASK_CODE_VA, 1,
                                    AETHER_VM_EXECUTE, 0, 0) ||
        !aether_vm_space_region_add(&task->space, TASK_STACK_VA, 1,
                                    AETHER_VM_WRITE, 1, 0) ||
        !aether_vm_space_map_page(&task->space, TASK_CODE_VA,
                                  task->code_page, AETHER_VM_EXECUTE) ||
        !aether_vm_space_map_page(&task->space, TASK_STACK_VA,
                                  task->stack_page, AETHER_VM_WRITE)) return false;

    task->entry = TASK_CODE_VA + entry_offset;
    task->user_stack = TASK_STACK_VA + AETHER_VM_PAGE_SIZE - 16u;
    uintptr_t top = (uintptr_t)(task->kernel_stack + sizeof(task->kernel_stack));
    struct aether_exception_frame *frame =
        (struct aether_exception_frame *)(top - sizeof(*frame));
    clear_bytes(frame, sizeof(*frame));
    frame->r12 = peer;
    frame->rip = task->entry;
    frame->cs = 0x2bu;
    frame->rflags = 0x2u; /* Keep external interrupts masked until an IRQ path exists. */
    frame->user_rsp = task->user_stack;
    frame->user_ss = 0x33u;
    task->saved_frame = frame;
    task->state = TASK_READY;
    return true;
}

bool aether_task_prepare(void) {
    if (prepared) return false;
    clear_bytes(tasks, sizeof(tasks));
    current_task = -1;
    task_switches = 0;
    passed = false;
    cleanup_succeeded = true;
    size_t receiver_offset = (size_t)(aether_task_receiver - aether_task_sender);
    if (!create_task(&tasks[0], TASK_HANDLE_SENDER, TASK_HANDLE_RECEIVER, 0) ||
        !create_task(&tasks[1], TASK_HANDLE_RECEIVER, TASK_HANDLE_SENDER,
                     receiver_offset) ||
        tasks[0].space.root_physical == tasks[1].space.root_physical) {
        aether_vm_activate_kernel();
        cleanup_succeeded = cleanup_task(&tasks[0]) && cleanup_succeeded;
        cleanup_succeeded = cleanup_task(&tasks[1]) && cleanup_succeeded;
        clear_bytes(tasks, sizeof(tasks));
        return false;
    }
    tasks[0].state = TASK_RUNNING;
    current_task = 0;
    prepared = true;
    return true;
}

static int32_t find_handle(uint64_t handle) {
    for (uint32_t i = 0; i < TASK_COUNT; ++i)
        if (tasks[i].state != TASK_UNUSED && tasks[i].state != TASK_DEAD &&
            tasks[i].handle == handle) return (int32_t)i;
    return -1;
}

static int32_t select_next(void) {
    for (uint32_t step = 1; step <= TASK_COUNT; ++step) {
        uint32_t candidate = ((uint32_t)current_task + step) % TASK_COUNT;
        if (tasks[candidate].state == TASK_READY) return (int32_t)candidate;
    }
    return -1;
}

static struct aether_exception_frame *switch_to(int32_t next) {
    if (current_task >= 0 && tasks[current_task].state == TASK_RUNNING)
        tasks[current_task].state = TASK_READY;
    if (next < 0) {
        aether_vm_activate_kernel();
        for (uint32_t i = 0; i < TASK_COUNT; ++i)
            cleanup_succeeded = cleanup_task(&tasks[i]) && cleanup_succeeded;
        passed = tasks[0].state == TASK_DEAD && tasks[1].state == TASK_DEAD &&
                 task_switches >= 4u && cleanup_succeeded;
        prepared = false;
        current_task = -1;
        return 0;
    }
    if (current_task >= 0 && tasks[current_task].state == TASK_DEAD) {
        if (!aether_vm_space_activate(&tasks[next].space)) return 0;
        if (!cleanup_task(&tasks[current_task])) return 0;
    } else if (!aether_vm_space_activate(&tasks[next].space)) {
        return 0;
    }
    current_task = next;
    tasks[next].state = TASK_RUNNING;
    ++task_switches;
    return tasks[next].saved_frame;
}

struct aether_exception_frame *aether_task_dispatch(
    struct aether_exception_frame *frame) {
    if (!prepared || current_task < 0 || !frame || frame->vector != 128u ||
        (frame->cs & 3u) != 3u) return 0;
    struct task_control *current = &tasks[current_task];
    current->saved_frame = frame;
    switch (frame->rax) {
    case AETHER_SYSCALL_YIELD: {
        frame->rax = 0;
        int32_t next = select_next();
        return next < 0 ? frame : switch_to(next);
    }
    case AETHER_SYSCALL_IPC_SEND: {
        int32_t receiver = find_handle(frame->rdi);
        uint64_t length = frame->rdx;
        if (receiver < 0 || frame->rdi != current->peer_handle) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
        } else if (length > AETHER_SYSCALL_MAX_MESSAGE) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
        } else if (!user_range(current, frame->rsi, length, false)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        } else if (tasks[receiver].mailbox.full) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN;
        } else {
            struct task_mailbox *box = &tasks[receiver].mailbox;
            const volatile uint8_t *source = (const volatile uint8_t *)(uintptr_t)frame->rsi;
            for (uint64_t i = 0; i < length; ++i) box->bytes[i] = source[i];
            box->length = (uint32_t)length;
            box->full = true;
            frame->rax = length;
        }
        return frame;
    }
    case AETHER_SYSCALL_IPC_RECEIVE: {
        uint64_t capacity = frame->rsi;
        if (capacity > AETHER_SYSCALL_MAX_MESSAGE) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
        } else if (!user_range(current, frame->rdi, capacity, true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        } else if (!current->mailbox.full) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN;
        } else if (current->mailbox.length > capacity) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
        } else {
            volatile uint8_t *target = (volatile uint8_t *)(uintptr_t)frame->rdi;
            for (uint32_t i = 0; i < current->mailbox.length; ++i)
                target[i] = current->mailbox.bytes[i];
            frame->rax = current->mailbox.length;
            current->mailbox.full = false;
            current->mailbox.length = 0;
        }
        return frame;
    }
    case AETHER_SYSCALL_EXIT:
        current->mailbox.full = false;
        current->state = TASK_DEAD;
        return switch_to(select_next());
    default:
        frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_ENOSYS;
        return frame;
    }
}

bool aether_task_active(void) { return prepared; }
bool aether_task_test_passed(void) { return passed; }
const struct aether_vm_space *aether_task_address_space(void) {
    return current_task < 0 ? 0 : &tasks[current_task].space;
}
uintptr_t aether_task_kernel_stack_top(void) {
    return current_task < 0 ? 0 :
        (uintptr_t)(tasks[current_task].kernel_stack + TASK_KERNEL_STACK_SIZE);
}
uint64_t aether_task_first_entry(void) { return tasks[0].entry; }
uint64_t aether_task_first_user_stack(void) { return tasks[0].user_stack; }
