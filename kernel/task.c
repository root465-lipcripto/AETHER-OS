#include "task.h"
#include "uart.h"
#include "keyboard.h"
#include "mouse.h"
#include "framebuffer.h"
#include "compositor.h"
#include "aex.h"
#include "afs.h"
#include "heap.h"
#include "memory.h"
#include "user_memory.h"
#include "fpu.h"
#include "tls.h"
#include "syscall.h"
#include "task_input.h"
#include "lapic.h"
#include "smp.h"
#include "ipc_queue.h"
#include "net_packet.h"
#include "virtio_net.h"
#include "block.h"
#include "random.h"
#include "rtc.h"
#include "acpi.h"
#include <stddef.h>

#define TASK_COUNT 12u
#define TASK_CHILD_COUNT_MAX 4u
_Static_assert(TASK_CHILD_COUNT_MAX == AETHER_TASK_CHILDREN_MAX,
               "task-child enumeration quota must match task limits");
_Static_assert(AETHER_TASK_SYSTEM_MAX == TASK_COUNT - 2u,
               "system task snapshot capacity must match AEX task slots");
#define TASK_IPC_SEND_CAPS_MAX 4u
#define TASK_KERNEL_STACK_SIZE 8192u
#define TASK_CODE_PAGES_MAX (AETHER_AEX_MAX_CODE / AETHER_VM_PAGE_SIZE)
#define TASK_DATA_PAGES_MAX (AETHER_AEX_MAX_DATA_BSS / AETHER_VM_PAGE_SIZE)
#define TASK_STACK_PAGES_MAX AETHER_AEX_MAX_STACK_PAGES
#define TASK_HANDLE_SENDER UINT64_C(0xa37e00010001)
#define TASK_HANDLE_RECEIVER UINT64_C(0xa37e00010002)
#define TASK_CODE_VA (AETHER_VM_USER_BASE + UINT64_C(0x1000))
#define TASK_STACK_VA (AETHER_VM_USER_BASE + UINT64_C(0x4000))
#define TASK_AEX_CODE_VA (AETHER_VM_USER_BASE + UINT64_C(0x10000))
#define TASK_AEX_DATA_VA (AETHER_VM_USER_BASE + UINT64_C(0x50000))
#define TASK_AEX_STACK_VA (AETHER_VM_USER_BASE + UINT64_C(0xa0000))
#define TASK_THREAD_STACK_BASE (AETHER_VM_USER_BASE + UINT64_C(0x200000))
#define TASK_THREAD_STACK_STRIDE UINT64_C(0x10000)
#define TASK_AEX_EXIT_MARKER UINT64_C(0x4145582d52554e31)
#define TASK_UART_COM1 0x3f8u
#define TASK_FILE_CAPS_MAX AETHER_TASK_FILE_CAPS_MAX

_Static_assert(sizeof(struct aether_task_file_cap) == 64u,
               "AEX file-capability descriptor ABI size changed");
_Static_assert(sizeof(struct aether_task_args) == 520u, "AEX argument ABI size changed");

#ifndef AETHER_TEST_INPUT_BLOCK
#define AETHER_TEST_INPUT_BLOCK 0
#endif

enum task_state {
    TASK_UNUSED, TASK_READY, TASK_RUNNING, TASK_BLOCKED, TASK_ZOMBIE, TASK_DEAD
};
enum task_block_reason {
    TASK_BLOCK_NONE, TASK_BLOCK_CHILD, TASK_BLOCK_CONSOLE, TASK_BLOCK_IPC,
    TASK_BLOCK_EVENT, TASK_BLOCK_SEND, TASK_BLOCK_FUTEX, TASK_BLOCK_NET, TASK_BLOCK_STORAGE, TASK_BLOCK_OUTPUT
};

struct storage_operation {
    uint64_t extent, generation, file_size, offset, target, deadline;
    uint32_t total, progress, within, chunk;
    bool active, submitted, deferred, writing;
};

struct task_memory {
    struct aether_vm_space space;
    struct aether_user_memory dynamic;
    uint64_t code_pages[TASK_CODE_PAGES_MAX];
    uint64_t data_pages[TASK_DATA_PAGES_MAX];
    uint32_t code_page_count, data_page_count, references;
};

struct task_control {
    struct task_memory *memory;
    struct aether_fpu_state fpu;
    uint64_t tls_base, tls_mapping;
    uint64_t stack_pages[TASK_STACK_PAGES_MAX];
    uint32_t stack_page_count;
    uint64_t stack_base;
    uint64_t handle;
    uint64_t peer_handle;
    uint64_t parent_handle;
    uint64_t child_handles[TASK_CHILD_COUNT_MAX];
    uint64_t ipc_send_handles[TASK_IPC_SEND_CAPS_MAX];
    uint32_t ipc_send_cap_count;
    uint64_t waiting_child_handle;
    uint64_t waiting_send_handle;
    uint64_t waiting_futex;
    uint64_t event_deadline;
    uint64_t entry;
    uint64_t user_stack;
    uint64_t exit_value;
    uint64_t graphics_handle;
    uint64_t graphics_order;
    uint32_t *graphics_pixels;
    uint32_t graphics_width;
    uint32_t graphics_height;
    int32_t graphics_x;
    int32_t graphics_y;
    bool graphics_visible, graphics_fullscreen, graphics_dirty;
    uint32_t graphics_left, graphics_top, graphics_right, graphics_bottom;
    uint32_t afs_rights;
    bool network_right;
    bool system_control_right;
    bool system_task_list_right;
    uint32_t executable_name_length;
    char executable_name[AETHER_SYSCALL_MAX_TASK_NAME];
    struct storage_operation storage;
    bool fs_wait, fs_wait_driver;
    uint64_t fs_wait_deadline;
    uint32_t afs_file_cap_count;
    struct aether_task_file_cap afs_file_caps[TASK_FILE_CAPS_MAX];
    uint32_t afs_path_rights;
    char afs_path[AETHER_SYSCALL_MAX_AFS_PATH + 1u];
    bool executable;
    bool terminate_requested;
    bool capture_output, capture_overflow, stream_output, stream_broken;
    uint32_t capture_head, capture_count;
    uint8_t capture_bytes[AETHER_TASK_CAPTURE_CAPACITY];
    struct aether_task_input input;
    uint8_t block_reason;
    bool console_read_active;
    bool console_read_interruptible;
    uint16_t console_read_length;
    uint8_t kernel_stack[TASK_KERNEL_STACK_SIZE] __attribute__((aligned(16)));
    struct aether_exception_frame *saved_frame;
    struct aether_ipc_queue mailbox;
    enum task_state state;
};

static struct task_control tasks[TASK_COUNT];
/* Address spaces outlive their initial task when threads still reference them. */
static struct task_memory task_memories[TASK_COUNT];
static uint8_t idle_kernel_stack[4096] __attribute__((aligned(16)));
struct task_cpu_state {
    int32_t current;
    struct aether_exception_frame *idle_frame;
};
static struct task_cpu_state task_cpus[AETHER_SMP_CPU_MAX] = {{.current = -1}};
static struct task_cpu_state *task_cpu(void) {
    return &task_cpus[aether_smp_cpu_index()];
}
#define current_task (task_cpu()->current)
#define idle_saved_frame (task_cpu()->idle_frame)
static void reset_task_cpus(void) {
    for (uint32_t i = 0; i < AETHER_SMP_CPU_MAX; ++i) {
        task_cpus[i].current = -1;
        task_cpus[i].idle_frame = 0;
    }
}
static uint32_t task_switches;
static bool prepared;
void aether_task_fpu_save(const struct aether_exception_frame *frame) {
    if (frame && (frame->cs & 3u) == 3u && prepared && current_task >= 0)
        aether_fpu_save(&tasks[current_task].fpu);
}

void aether_task_fpu_restore(const struct aether_exception_frame *frame) {
    if (frame && (frame->cs & 3u) == 3u && prepared && current_task >= 0)
        aether_fpu_restore(&tasks[current_task].fpu);
}

void aether_task_fpu_restore_initial(void) {
    if (prepared && current_task >= 0) aether_fpu_restore(&tasks[current_task].fpu);
    else aether_fpu_restore_default();
}

void aether_task_tls_restore(const struct aether_exception_frame *frame) {
    if (frame && (frame->cs & 3u) == 3u)
        aether_tls_set_base(prepared && current_task >= 0 ? tasks[current_task].tls_base : 0);
}

void aether_task_tls_restore_initial(void) {
    aether_tls_set_base(prepared && current_task >= 0 ? tasks[current_task].tls_base : 0);
}
static bool preemption_enabled;
static bool user_interrupts_enabled;
static bool passed;
static bool cleanup_succeeded;
static uint32_t aex_loaded_count;
static uint32_t aex_spawn_count;
static uint32_t aex_completed_count;
static bool aex_exits_valid;
static uint64_t aex_first_bad_exit;
static uint64_t next_aex_handle = UINT64_C(0xa37e00020000);
static uint64_t next_graphics_handle = UINT64_C(0xa37e00030000);
static uint64_t next_graphics_order;
static uint64_t ipc_block_count;
static uint64_t ipc_wake_count;
static uint64_t user_cpu_mask;
static uint32_t peak_running;
static uint32_t remote_terminations;

/* Called while the kernel lock is held, or before AP scheduling starts. */
static void record_running_tasks(void) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < TASK_COUNT; ++i)
        if (tasks[i].state == TASK_RUNNING) ++count;
    if (count > peak_running) peak_running = count;
}
static void record_user_cpu(void) {
    user_cpu_mask |= UINT64_C(1) << aether_smp_cpu_index();
}
uint64_t aether_task_user_cpu_mask(void) { return user_cpu_mask; }
uint32_t aether_task_peak_running(void) { return peak_running; }
uint32_t aether_task_remote_terminations(void) { return remote_terminations; }

static int32_t select_next(void);
static struct aether_exception_frame *switch_to(int32_t next);
static void prepare_idle_frame(void);
static void task_record_exit(struct task_control *task, uint64_t exit_value);

extern uint8_t aether_task_sender[];
extern uint8_t aether_task_receiver[];
extern uint8_t aether_task_code_end[];

static void clear_bytes(void *target, size_t length) {
    uint8_t *bytes = target;
    for (size_t i = 0; i < length; ++i) bytes[i] = 0;
}

static struct task_memory *allocate_task_memory(void) {
    for (uint32_t i = 0; i < TASK_COUNT; ++i) {
        if (task_memories[i].references) continue;
        clear_bytes(&task_memories[i], sizeof(task_memories[i]));
        task_memories[i].references = 1;
        return &task_memories[i];
    }
    return 0;
}

static int32_t graphics_foreground_task(void) {
    int32_t foreground = -1;
    uint64_t order = 0;
    for (uint32_t slot = 0; slot < TASK_COUNT; ++slot) {
        const struct task_control *task = &tasks[slot];
        if (!task->graphics_pixels || !task->graphics_visible) continue;
        if (foreground < 0 || task->graphics_order > order) {
            foreground = (int32_t)slot;
            order = task->graphics_order;
        }
    }
    return foreground;
}

uint64_t aether_task_graphics_input_owner(void) {
    int32_t foreground = graphics_foreground_task();
    return foreground < 0 ? 0 : tasks[foreground].handle;
}

static bool render_graphics_surfaces(void) {
    struct aether_compositor_layer layers[TASK_COUNT];
    uint64_t orders[TASK_COUNT];
    size_t count = 0;
    bool fullscreen = false;
    for (uint32_t slot = 0; slot < TASK_COUNT; ++slot) {
        const struct task_control *task = &tasks[slot];
        if (!task->graphics_pixels || !task->graphics_visible) continue;
        fullscreen |= task->graphics_fullscreen;
        size_t position = count;
        while (position != 0 && orders[position - 1u] > task->graphics_order) {
            layers[position] = layers[position - 1u];
            orders[position] = orders[position - 1u];
            --position;
        }
        layers[position].pixels = task->graphics_pixels;
        layers[position].width = task->graphics_width;
        layers[position].height = task->graphics_height;
        layers[position].stride = task->graphics_width;
        layers[position].x = task->graphics_x;
        layers[position].y = task->graphics_y;
        orders[position] = task->graphics_order;
        ++count;
    }
    if (count == 0) {
        aether_framebuffer_console_start();
        return true;
    }
    if (fullscreen)
        return aether_framebuffer_compose_fullscreen(layers, count, UINT32_C(0x000c131f));
    return aether_framebuffer_compose(layers, count, UINT32_C(0x000c131f));
}

static bool release_graphics_surface(struct task_control *task) {
    if (!task->graphics_pixels) return true;
    bool redraw = task->graphics_visible;
    if (!aether_heap_free(task->graphics_pixels)) return false;
    task->graphics_handle = 0;
    task->graphics_fullscreen = false;
    task->graphics_order = 0;
    task->graphics_pixels = 0;
    task->graphics_width = 0;
    task->graphics_height = 0;
    task->graphics_x = 0;
    task->graphics_y = 0;
    task->graphics_visible = false;
    if (redraw && aether_framebuffer_ready()) return render_graphics_surfaces();
    return true;
}

static __attribute__((noreturn)) void task_idle_entry(void) {
    for (;;) __asm__ volatile("sti; hlt" ::: "memory");
}

static void prepare_idle_frame(void) {
    uintptr_t stack_end = (uintptr_t)(idle_kernel_stack + sizeof(idle_kernel_stack));
    uintptr_t stack_top = stack_end - 8u;
    idle_saved_frame = (struct aether_exception_frame *)
        (stack_top - sizeof(*idle_saved_frame));
    clear_bytes(idle_saved_frame, sizeof(*idle_saved_frame));
    idle_saved_frame->rip = (uintptr_t)task_idle_entry;
    idle_saved_frame->cs = 0x08u;
    idle_saved_frame->rflags = 0x202u;
    idle_saved_frame->user_rsp = stack_top;
    idle_saved_frame->user_ss = 0x10u;
}

static bool task_blocks_remain(void) {
    /* A detached journal transaction still needs the bootstrap timer. */
    if (aether_afs_write_busy()) return true;
    for (uint32_t i = 0; i < TASK_COUNT; ++i)
        if (tasks[i].state == TASK_BLOCKED || tasks[i].state == TASK_RUNNING ||
            tasks[i].state == TASK_READY) return true;
    return false;
}

static inline void task_outb(uint16_t port, uint8_t value) {
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint8_t task_inb(uint16_t port) {
    uint8_t value;
    __asm__ volatile("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static void task_console_putc(char value) {
    aether_framebuffer_console_putc(value);
    if (value == '\n') {
        while ((task_inb(TASK_UART_COM1 + 5u) & 0x20u) == 0) { }
        task_outb(TASK_UART_COM1, '\r');
    }
    while ((task_inb(TASK_UART_COM1 + 5u) & 0x20u) == 0) { }
    task_outb(TASK_UART_COM1, (uint8_t)value);
}

static bool user_range(struct task_control *task, uint64_t address,
                       uint64_t length, bool write_access) {
    if (length == 0) return true;
    if (address < AETHER_VM_USER_BASE || address >= AETHER_VM_USER_LIMIT ||
        length > AETHER_VM_USER_LIMIT - address) return false;
    uint64_t end = address + length;
    for (uint64_t cursor = address; cursor < end;) {
        uint64_t flags = 0;
        if (!aether_vm_space_translate(&task->memory->space, cursor, 0, &flags) ||
            (flags & AETHER_VM_USER) == 0 ||
            (write_access && (flags & AETHER_VM_WRITE) == 0)) return false;
        uint64_t next = (cursor & ~(AETHER_VM_PAGE_SIZE - 1u)) +
                        AETHER_VM_PAGE_SIZE;
        cursor = next < end ? next : end;
    }
    return true;
}

static int64_t copy_user_filename(struct task_control *task, uint64_t address,
                                  uint64_t length, char *output) {
    if (length == 0) return -(int64_t)AETHER_SYSERR_EINVAL;
    if (length > AETHER_SYSCALL_MAX_TASK_NAME)
        return -(int64_t)AETHER_SYSERR_E2BIG;
    if (!user_range(task, address, length, false))
        return -(int64_t)AETHER_SYSERR_EFAULT;
    const volatile char *source = (const volatile char *)(uintptr_t)address;
    for (uint64_t i = 0; i < length; ++i) {
        if ((uint8_t)source[i] < 32u || (uint8_t)source[i] == 127u || source[i] == '/')
            return -(int64_t)AETHER_SYSERR_EINVAL;
        output[i] = source[i];
    }
    output[length] = '\0';
    if ((length == 1 && output[0] == '.') ||
        (length == 2 && output[0] == '.' && output[1] == '.'))
        return -(int64_t)AETHER_SYSERR_EINVAL;
    return 0;
}

static int64_t copy_user_afs_path(struct task_control *task, uint64_t address,
                                  uint64_t length, char *output) {
    if (!length) return -(int64_t)AETHER_SYSERR_EINVAL;
    if (length > AETHER_SYSCALL_MAX_AFS_PATH) return -(int64_t)AETHER_SYSERR_E2BIG;
    if (!user_range(task, address, length, false)) return -(int64_t)AETHER_SYSERR_EFAULT;
    const volatile char *source = (const volatile char *)(uintptr_t)address;
    for (uint64_t i = 0; i < length; ++i) {
        if ((uint8_t)source[i] < 32u || (uint8_t)source[i] == 127u)
            return -(int64_t)AETHER_SYSERR_EINVAL;
        output[i] = source[i];
    }
    output[length] = 0;
    return 0;
}

static bool file_cap_matches_name(const struct aether_task_file_cap *cap,
                                  const char *name) {
    for (uint32_t i = 0; i < cap->name_length; ++i)
        if (cap->name[i] != name[i]) return false;
    return name[cap->name_length] == '\0';
}

static bool file_caps_have_same_name(const struct aether_task_file_cap *left,
                                     const struct aether_task_file_cap *right) {
    if (left->name_length != right->name_length) return false;
    for (uint32_t i = 0; i < left->name_length; ++i)
        if (left->name[i] != right->name[i]) return false;
    return true;
}

static bool task_has_afs_right(const struct task_control *task,
                               const char *name, uint32_t right) {
    if ((task->afs_rights & right) != 0) return true;
    for (uint32_t i = 0; i < task->afs_file_cap_count; ++i) {
        const struct aether_task_file_cap *cap = &task->afs_file_caps[i];
        if ((cap->rights & right) != 0 && file_cap_matches_name(cap, name))
            return true;
    }
    return false;
}

static bool task_has_any_afs_right(const struct task_control *task,
                                   uint32_t right) {
    if ((task->afs_rights & right) != 0) return true;
    for (uint32_t i = 0; i < task->afs_file_cap_count; ++i)
        if ((task->afs_file_caps[i].rights & right) != 0) return true;
    return false;
}

/* Paths are rooted at the volume. Normalize only the optional leading slash.
   Reject aliases before comparing a capability. */
static const char *canonical_afs_path(const char *path) {
    if (*path == '/') ++path;
    const char *cursor = path;
    uint32_t depth = 0;
    for (;;) {
        const char *start = cursor;
        uint32_t length = 0;
        while (*cursor && *cursor != '/') {
            if ((uint8_t)*cursor < 32u || (uint8_t)*cursor == 127u || ++length > 56u)
                return 0;
            ++cursor;
        }
        if (!length || (length == 1 && start[0] == '.') ||
            (length == 2 && start[0] == '.' && start[1] == '.') || ++depth > 16u)
            return 0;
        if (!*cursor) return path;
        ++cursor;
    }
}

static bool task_has_path_right(const struct task_control *task, const char *path, uint32_t right) {
    const char *canonical = canonical_afs_path(path);
    if (!canonical) return false;
    if (task->afs_rights & right) return true;
    if (task->afs_path_rights & right) {
        uint32_t i = 0;
        while (canonical[i] && canonical[i] == task->afs_path[i]) ++i;
        if (!canonical[i] && !task->afs_path[i]) return true;
    }
    for (const char *p = canonical; *p; ++p) if (*p == '/') return false;
    return task_has_afs_right(task, canonical, right);
}

static bool task_can_rename_file(const struct task_control *task, const char *name) {
    return task_has_afs_right(task, name, AETHER_TASK_RIGHT_AFS_WRITE) ||
           task_has_afs_right(task, name, AETHER_TASK_RIGHT_AFS_RENAME);
}

static int64_t copy_user_file_caps(struct task_control *task, uint64_t address,
                                   uint64_t count,
                                   struct aether_task_file_cap *caps_out) {
    if (count > TASK_FILE_CAPS_MAX)
        return -(int64_t)AETHER_SYSERR_E2BIG;
    if (count == 0) return 0;
    uint64_t bytes = count * sizeof(struct aether_task_file_cap);
    if (!user_range(task, address, bytes, false))
        return -(int64_t)AETHER_SYSERR_EFAULT;
    const volatile uint8_t *source = (const volatile uint8_t *)(uintptr_t)address;
    for (uint64_t i = 0; i < count; ++i) {
        uint8_t *destination = (uint8_t *)&caps_out[i];
        for (uint32_t byte = 0; byte < sizeof(caps_out[i]); ++byte)
            destination[byte] = source[i * sizeof(caps_out[i]) + byte];
        struct aether_task_file_cap *cap = &caps_out[i];
        if (cap->name_length == 0 ||
            cap->name_length > AETHER_TASK_FILE_CAP_NAME_MAX ||
            cap->rights == 0 ||
            (cap->rights & ~AETHER_TASK_RIGHT_AFS_FILE_ALL) != 0)
            return -(int64_t)AETHER_SYSERR_EINVAL;
        for (uint32_t byte = 0; byte < cap->name_length; ++byte) {
            char value = cap->name[byte];
            if (value == '\0' || value == '/')
                return -(int64_t)AETHER_SYSERR_EINVAL;
        }
        if ((cap->name_length == 1 && cap->name[0] == '.') ||
            (cap->name_length == 2 && cap->name[0] == '.' &&
             cap->name[1] == '.'))
            return -(int64_t)AETHER_SYSERR_EINVAL;
        for (uint32_t byte = cap->name_length;
             byte < AETHER_TASK_FILE_CAP_NAME_MAX; ++byte)
            if (cap->name[byte] != '\0')
                return -(int64_t)AETHER_SYSERR_EINVAL;
        char checked_name[AETHER_TASK_FILE_CAP_NAME_MAX + 1u];
        for (uint32_t byte = 0; byte < cap->name_length; ++byte)
            checked_name[byte] = cap->name[byte];
        checked_name[cap->name_length] = '\0';
        for (uint64_t previous = 0; previous < i; ++previous)
            if (file_caps_have_same_name(&caps_out[previous], cap))
                return -(int64_t)AETHER_SYSERR_EINVAL;
        for (uint32_t right = AETHER_TASK_RIGHT_AFS_READ;
             right <= AETHER_TASK_RIGHT_AFS_DELETE; right <<= 1u) {
            if ((cap->rights & right) != 0 &&
                !task_has_afs_right(task, checked_name, right))
                return -(int64_t)AETHER_SYSERR_EPERM;
        }
    }
    return 0;
}

static int64_t copy_user_task_args(struct task_control *task, uint64_t address,
                                   struct aether_task_args *out) {
    if (!user_range(task, address, sizeof(*out), false))
        return -(int64_t)AETHER_SYSERR_EFAULT;
    const volatile uint8_t *src = (const volatile uint8_t *)(uintptr_t)address;
    for (size_t i = 0; i < sizeof(*out); ++i) ((uint8_t *)out)[i] = src[i];
    if (out->reserved != 0 || out->count > AETHER_TASK_ARGS_MAX)
        return -(int64_t)AETHER_SYSERR_EINVAL;
    for (uint32_t i = 0; i < out->count; ++i) {
        bool terminated = false;
        for (uint32_t j = 0; j < AETHER_TASK_ARG_SIZE; ++j)
            if (out->values[i][j] == '\0') { terminated = true; break; }
        if (!terminated) return -(int64_t)AETHER_SYSERR_EINVAL;
    }
    return 0;
}

static int32_t find_handle(uint64_t handle);

/* Waiters are keyed by address space and virtual address. The kernel lock
   serializes the value check, queue insertion, wake and unmap operations. */
static uint32_t wake_futex(struct task_memory *memory, uint64_t start,
                           uint64_t end, uint64_t limit, int64_t result) {
    uint32_t count = 0;
    for (uint32_t i = 0; i < TASK_COUNT && count < limit; ++i) {
        struct task_control *task = &tasks[i];
        if (task->memory != memory || task->state != TASK_BLOCKED ||
            task->block_reason != TASK_BLOCK_FUTEX ||
            task->waiting_futex < start || task->waiting_futex >= end) continue;
        task->waiting_futex = 0;
        task->block_reason = TASK_BLOCK_NONE;
        task->saved_frame->rax = (uint64_t)result;
        task->state = TASK_READY;
        ++count;
    }
    return count;
}

static uint64_t mapping_size(const struct task_memory *memory, uint64_t base) {
    if (!base) return 0;
    for (uint32_t i = 0; i < AETHER_USER_MEMORY_MAX_MAPPINGS; ++i) {
        const struct aether_user_mapping *mapping = &memory->dynamic.mappings[i];
        if (mapping->base == base) return mapping->pages * AETHER_VM_PAGE_SIZE;
    }
    return 0;
}

static bool mapping_is_tls_owned(const struct task_memory *memory, uint64_t base) {
    if (!base) return false;
    for (uint32_t i = 0; i < TASK_COUNT; ++i)
        if (tasks[i].memory == memory && tasks[i].tls_mapping == base) return true;
    return false;
}

static bool cleanup_task(struct task_control *task) {
    if (!release_graphics_surface(task)) return false;
    struct task_memory *memory = task->memory;
    if (memory && memory->references == 1u) {
        if (memory->space.root_physical && !aether_vm_space_destroy(&memory->space)) return false;
        if (!aether_user_memory_release(&memory->dynamic)) return false;
        for (uint32_t i = 0; i < memory->code_page_count; ++i) {
            if (memory->code_pages[i] && !aether_page_free(memory->code_pages[i])) return false;
            memory->code_pages[i] = 0;
        }
        for (uint32_t i = 0; i < memory->data_page_count; ++i) {
            if (memory->data_pages[i] && !aether_page_free(memory->data_pages[i])) return false;
            memory->data_pages[i] = 0;
        }
    } else if (memory && task->stack_base) {
        if (task->tls_mapping) {
            uint64_t size = mapping_size(memory, task->tls_mapping);
            if (!size || aether_user_memory_unmap(&memory->dynamic, &memory->space,
                                                  task->tls_mapping) != 0) return false;
            (void)wake_futex(memory, task->tls_mapping, task->tls_mapping + size,
                             UINT64_MAX, -(int64_t)AETHER_SYSERR_EFAULT);
            task->tls_mapping = 0;
        }
        /* Siblings may still be running this root. Remove only this stack,
           including its guards, and complete the remote shootdown first. */
        if (!aether_vm_space_region_remove(&memory->space, task->stack_base)) return false;
        (void)wake_futex(memory, task->stack_base,
                         task->stack_base + task->stack_page_count * AETHER_VM_PAGE_SIZE,
                         UINT64_MAX, -(int64_t)AETHER_SYSERR_EFAULT);
    }
    task->stack_base = 0;
    for (uint32_t i = 0; i < task->stack_page_count; ++i) {
        if (task->stack_pages[i] && !aether_page_free(task->stack_pages[i])) return false;
        task->stack_pages[i] = 0;
    }
    task->stack_page_count = 0;
    if (memory) --memory->references;
    task->memory = 0;
    return true;
}

static bool create_task(struct task_control *task, uint64_t handle,
                        uint64_t peer, uint64_t entry_offset) {
    aether_fpu_state_init(&task->fpu);
    task->handle = handle;
    task->peer_handle = peer;
    task->memory = allocate_task_memory();
    if (!task->memory) return false;
    task->memory->code_pages[0] = aether_page_alloc();
    if (task->memory->code_pages[0]) task->memory->code_page_count = 1;
    task->stack_pages[0] = aether_page_alloc();
    if (task->stack_pages[0]) task->stack_page_count = 1;
    if (!task->memory->code_pages[0] || !task->stack_pages[0] ||
        !aether_vm_space_create(&task->memory->space)) return false;
    size_t code_size = (size_t)(aether_task_code_end - aether_task_sender);
    if (code_size == 0 || code_size > AETHER_VM_PAGE_SIZE ||
        entry_offset >= code_size) return false;
    const uint8_t *source = aether_task_sender;
    uint8_t *code = (uint8_t *)(uintptr_t)task->memory->code_pages[0];
    for (size_t i = 0; i < code_size; ++i) code[i] = source[i];
    uint8_t *user_stack = (uint8_t *)(uintptr_t)task->stack_pages[0];
    clear_bytes(user_stack, AETHER_VM_PAGE_SIZE);
    if (handle == TASK_HANDLE_SENDER)
        *(uint64_t *)(uintptr_t)(user_stack + 0x100u) = UINT64_C(0x4145544845522d31);
    else
        *(uint64_t *)(uintptr_t)(user_stack + 0x108u) = UINT64_C(0x41434b2d41455448);

    if (!aether_vm_space_region_add(&task->memory->space, TASK_CODE_VA, 1,
                                    AETHER_VM_EXECUTE, 0, 0) ||
        !aether_vm_space_region_add(&task->memory->space, TASK_STACK_VA, 1,
                                    AETHER_VM_WRITE, 1, 0) ||
        !aether_vm_space_map_page(&task->memory->space, TASK_CODE_VA,
                                  task->memory->code_pages[0], AETHER_VM_EXECUTE) ||
        !aether_vm_space_map_page(&task->memory->space, TASK_STACK_VA,
                                  task->stack_pages[0], AETHER_VM_WRITE)) return false;

    task->stack_base = TASK_STACK_VA;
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
    reset_task_cpus();
    prepare_idle_frame();
    current_task = -1;
    task_switches = 0;
    ipc_block_count = 0;
    ipc_wake_count = 0;
    passed = false;
    cleanup_succeeded = true;
    aex_loaded_count = 0;
    aex_spawn_count = 0;
    aex_completed_count = 0;
    aex_exits_valid = true;
    aex_first_bad_exit = 0;
    size_t receiver_offset = (size_t)(aether_task_receiver - aether_task_sender);
    if (!create_task(&tasks[0], TASK_HANDLE_SENDER, TASK_HANDLE_RECEIVER, 0) ||
        !create_task(&tasks[1], TASK_HANDLE_RECEIVER, TASK_HANDLE_SENDER,
                     receiver_offset) ||
        tasks[0].memory->space.root_physical == tasks[1].memory->space.root_physical) {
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

static int64_t load_aex_task(const char *name, uint64_t parent_handle,
                             uint32_t afs_rights,
                             bool network_right,
                             bool system_control_right,
                             const struct aether_task_file_cap *file_caps,
                             uint32_t file_cap_count,
                             const struct aether_task_args *args,
                             uint64_t *handle_out) {
    if (!name || !handle_out || file_cap_count > TASK_FILE_CAPS_MAX ||
        (file_cap_count != 0 && !file_caps))
        return -(int64_t)AETHER_SYSERR_EINVAL;
    if (!aether_afs_is_mounted()) return -(int64_t)AETHER_SYSERR_EIO;
    uint32_t slot = 2;
    while (slot < TASK_COUNT && tasks[slot].state != TASK_UNUSED &&
           tasks[slot].state != TASK_DEAD) ++slot;
    if (slot == TASK_COUNT) return -(int64_t)AETHER_SYSERR_EAGAIN;
    struct aether_afs_file file;
    if (!aether_afs_file_lookup(name, &file)) return -(int64_t)AETHER_SYSERR_ENOENT;
    if (file.size > AETHER_AEX_MAX_IMAGE || file.size < AETHER_AEX_HEADER_SIZE)
        return -(int64_t)AETHER_SYSERR_ENOEXEC;
    uint8_t *bytes = aether_heap_alloc(file.size);
    if (!bytes) return -(int64_t)AETHER_SYSERR_ENOMEM;
    uint32_t bytes_read = 0;
    struct aether_aex_image image;
    bool valid = aether_afs_file_read(&file, 0, bytes, (uint32_t)file.size,
                                      &bytes_read) &&
        bytes_read == file.size && aether_aex_validate(bytes, file.size, &image);
    if (!valid) {
        (void)aether_heap_free(bytes);
        return -(int64_t)AETHER_SYSERR_ENOEXEC;
    }
    struct task_control *task = &tasks[slot];
    if (task->state == TASK_DEAD && !cleanup_task(task)) {
        (void)aether_heap_free(bytes);
        return -(int64_t)AETHER_SYSERR_EIO;
    }
    clear_bytes(task, sizeof(*task));
    if (next_aex_handle >= UINT64_MAX - 1u) {
        (void)aether_heap_free(bytes);
        return -(int64_t)AETHER_SYSERR_EAGAIN;
    }
    task->handle = ++next_aex_handle;
    task->parent_handle = parent_handle;
    task->afs_rights = afs_rights;
    task->network_right = network_right;
    uint32_t executable_name_length = 0;
    while (executable_name_length < AETHER_SYSCALL_MAX_TASK_NAME &&
           name[executable_name_length]) ++executable_name_length;
    if (executable_name_length == 0) {
        clear_bytes(task, sizeof(*task));
        (void)aether_heap_free(bytes);
        return -(int64_t)AETHER_SYSERR_EINVAL;
    }
    task->executable_name_length = executable_name_length;
    for (uint32_t i = 0; i < executable_name_length; ++i)
        task->executable_name[i] = name[i];
    /* Only the boot init process receives global task visibility. */
    task->system_task_list_right = parent_handle == 0 &&
        executable_name_length == 8u && name[0] == 'i' && name[1] == 'n' &&
        name[2] == 'i' && name[3] == 't' && name[4] == '.' && name[5] == 'a' &&
        name[6] == 'e' && name[7] == 'x';
    /* Only the boot init process receives the system-control capability. */
    task->system_control_right = system_control_right ||
                                 (parent_handle == 0 && name[0] == 'i' &&
                                 name[1] == 'n' && name[2] == 'i' &&
                                 name[3] == 't' &&
                                 (name[4] == '\0' ||
                                  (name[4] == '.' && name[5] == 'a' &&
                                   name[6] == 'e' && name[7] == 'x' &&
                                   name[8] == '\0')));
    task->afs_file_cap_count = file_cap_count;
    for (uint32_t i = 0; i < file_cap_count; ++i)
        task->afs_file_caps[i] = file_caps[i];
    task->executable = true;
    aether_fpu_state_init(&task->fpu);
    task->memory = allocate_task_memory();
    if (!task->memory) goto fail;
    if (!aether_vm_space_create(&task->memory->space)) goto fail;

    uint32_t code_pages = (image.code_size + (uint32_t)AETHER_VM_PAGE_SIZE - 1u) /
                          (uint32_t)AETHER_VM_PAGE_SIZE;
    uint32_t data_memory_size = image.data_size + image.bss_size;
    uint32_t data_pages = (data_memory_size + (uint32_t)AETHER_VM_PAGE_SIZE - 1u) /
                          (uint32_t)AETHER_VM_PAGE_SIZE;
    uint64_t stack_bytes = (uint64_t)image.stack_pages * AETHER_VM_PAGE_SIZE;
    if (!aether_vm_space_region_add(&task->memory->space, TASK_AEX_CODE_VA, code_pages,
                                    AETHER_VM_EXECUTE, 0, 0) ||
        (data_pages && !aether_vm_space_region_add(&task->memory->space, TASK_AEX_DATA_VA,
                                    data_pages, AETHER_VM_WRITE, 0, 0)) ||
        !aether_vm_space_region_add(&task->memory->space, TASK_AEX_STACK_VA,
                                    image.stack_pages, AETHER_VM_WRITE, 1, 1))
        goto fail;

    task->stack_base = TASK_AEX_STACK_VA;
    for (uint32_t i = 0; i < code_pages; ++i) {
        task->memory->code_pages[i] = aether_page_alloc();
        if (!task->memory->code_pages[i]) goto fail;
        ++task->memory->code_page_count;
        if (!aether_vm_space_map_page(&task->memory->space,
                TASK_AEX_CODE_VA + (uint64_t)i * AETHER_VM_PAGE_SIZE,
                task->memory->code_pages[i], AETHER_VM_EXECUTE)) goto fail;
    }
    for (uint32_t i = 0; i < data_pages; ++i) {
        task->memory->data_pages[i] = aether_page_alloc();
        if (!task->memory->data_pages[i]) goto fail;
        ++task->memory->data_page_count;
        if (!aether_vm_space_map_page(&task->memory->space,
                TASK_AEX_DATA_VA + (uint64_t)i * AETHER_VM_PAGE_SIZE,
                task->memory->data_pages[i], AETHER_VM_WRITE)) goto fail;
    }
    for (uint32_t i = 0; i < image.stack_pages; ++i) {
        task->stack_pages[i] = aether_page_alloc();
        if (!task->stack_pages[i]) goto fail;
        ++task->stack_page_count;
        if (!aether_vm_space_map_page(&task->memory->space,
                TASK_AEX_STACK_VA + (uint64_t)i * AETHER_VM_PAGE_SIZE,
                task->stack_pages[i], AETHER_VM_WRITE)) goto fail;
    }
    for (uint32_t i = 0; i < code_pages; ++i)
        clear_bytes((void *)(uintptr_t)task->memory->code_pages[i], AETHER_VM_PAGE_SIZE);
    for (uint32_t i = 0; i < data_pages; ++i)
        clear_bytes((void *)(uintptr_t)task->memory->data_pages[i], AETHER_VM_PAGE_SIZE);
    for (uint32_t i = 0; i < image.stack_pages; ++i)
        clear_bytes((void *)(uintptr_t)task->stack_pages[i], AETHER_VM_PAGE_SIZE);
    for (uint32_t i = 0; i < image.code_size; ++i)
        ((uint8_t *)(uintptr_t)task->memory->code_pages[i / AETHER_VM_PAGE_SIZE])
            [i % AETHER_VM_PAGE_SIZE] = bytes[image.code_offset + i];
    if (image.data_size) {
        for (uint32_t i = 0; i < image.data_size; ++i)
            ((uint8_t *)(uintptr_t)task->memory->data_pages[i / AETHER_VM_PAGE_SIZE])
                [i % AETHER_VM_PAGE_SIZE] = bytes[image.data_offset + i];
    }
    task->entry = TASK_AEX_CODE_VA + image.entry_offset;
    task->user_stack = TASK_AEX_STACK_VA + stack_bytes - 16u;
    uintptr_t top = (uintptr_t)(task->kernel_stack + sizeof(task->kernel_stack));
    task->saved_frame = (struct aether_exception_frame *)(top - sizeof(*task->saved_frame));
    clear_bytes(task->saved_frame, sizeof(*task->saved_frame));
    task->saved_frame->rip = task->entry;
    task->saved_frame->r12 = parent_handle;
    if (args) {
        /* Reserve the top 1 KiB above the initial RSP for argv. */
        task->user_stack -= 1024u;
        uint8_t *page = (uint8_t *)(uintptr_t)task->stack_pages[image.stack_pages - 1u];
        uint64_t base = TASK_AEX_STACK_VA + stack_bytes - 1024u;
        uint64_t *argv = (uint64_t *)(void *)(page + AETHER_VM_PAGE_SIZE - 1024u);
        size_t offset = AETHER_VM_PAGE_SIZE - 1024u + 96u;
        for (uint32_t i = 0; i <= args->count; ++i) {
            const char *value = i == 0 ? name : args->values[i - 1u];
            argv[i] = base + (offset - (AETHER_VM_PAGE_SIZE - 1024u));
            do { page[offset++] = (uint8_t)*value; } while (*value++ != '\0');
        }
        argv[args->count + 1u] = 0;
        task->saved_frame->rdi = args->count + 1u;
        task->saved_frame->rsi = base;
    }
    task->saved_frame->cs = 0x2bu;
    task->saved_frame->rflags = user_interrupts_enabled ? 0x202u : 0x2u;
    task->saved_frame->user_rsp = task->user_stack;
    task->saved_frame->user_ss = 0x33u;
    task->state = TASK_READY;
    if (!aether_heap_free(bytes)) goto fail;
    ++aex_loaded_count;
    if (parent_handle != 0) ++aex_spawn_count;
    *handle_out = task->handle;
    return 0;

fail:
    cleanup_succeeded = cleanup_task(task);
    clear_bytes(task, sizeof(*task));
    (void)aether_heap_free(bytes);
    return -(int64_t)AETHER_SYSERR_ENOMEM;
}

bool aether_task_load_aex(const char *name) {
    uint64_t ignored_handle = 0;
    return load_aex_task(name, 0, AETHER_TASK_RIGHT_AFS_ALL,
                         true, false, 0, 0, 0, &ignored_handle) == 0;
}

bool aether_task_start_loaded(void) {
    if (prepared) return false;
    reset_task_cpus();
    prepare_idle_frame();
    int32_t first = -1;
    for (uint32_t i = 2; i < TASK_COUNT; ++i) {
        if (tasks[i].state == TASK_READY) {
            first = (int32_t)i;
            break;
        }
    }
    if (first < 0) return false;
    current_task = first;
    tasks[first].state = TASK_RUNNING;
    user_cpu_mask = 0;
    peak_running = 1;
    remote_terminations = 0;
    task_switches = 0;
    cleanup_succeeded = true;
    passed = false;
    aex_spawn_count = 0;
    aex_completed_count = 0;
    aex_exits_valid = true;
    aex_first_bad_exit = 0;
    prepared = true;
    return true;
}

void aether_task_set_preemption(bool enabled) {
    preemption_enabled = enabled;
}

void aether_task_set_user_interrupts(bool enabled) {
    user_interrupts_enabled = enabled;
}

static uint64_t clock_ticks;

bool aether_task_storage_ready(void) {
    if (!prepared) return false;
    bool woke = false;
    for (uint32_t i = 0; i < TASK_COUNT; ++i) {
        struct task_control *task = &tasks[i];
        if (task->state != TASK_BLOCKED || task->block_reason != TASK_BLOCK_STORAGE)
            continue;
        bool ready;
        if (task->fs_wait) {
            ready = (int64_t)(clock_ticks - task->fs_wait_deadline) >= 0 ||
                ((!aether_afs_write_busy() || aether_afs_write_owned(task->handle)) &&
                 (!task->fs_wait_driver || aether_block_async_available(task->handle)));
        } else {
            ready = (int64_t)(clock_ticks - task->storage.deadline) >= 0 ||
                aether_block_async_available(task->handle);
        }
        if (ready) {
            task->block_reason = TASK_BLOCK_NONE;
            task->state = TASK_READY;
            woke = true;
        }
    }
    return woke;
}

struct aether_exception_frame *aether_task_timer_tick(
    struct aether_exception_frame *frame) {
    if (aether_smp_cpu_index() == 0) ++clock_ticks;
    bool timer = frame && (frame->vector == 32u || frame->vector == AETHER_LAPIC_TIMER_VECTOR);
    if (prepared && timer && aether_smp_cpu_index() == 0) {
        /* Devices without MSI-X are checked here without busy waiting. */
        aether_block_poll();
        aether_afs_write_pump(clock_ticks);
        aether_task_storage_ready();
    }
    if (prepared && frame && (frame->cs & 3u) == 3u) record_user_cpu();
    if (prepared && timer && current_task >= 0 && (frame->cs & 3u) == 3u &&
        tasks[current_task].terminate_requested) {
        tasks[current_task].saved_frame = frame;
        task_record_exit(&tasks[current_task], AETHER_TASK_EXIT_TERMINATED);
        return switch_to(select_next());
    }
    if (prepared && timer) {
        for (uint32_t i = 0; i < TASK_COUNT; ++i) {
            if (tasks[i].state == TASK_BLOCKED &&
                (tasks[i].block_reason == TASK_BLOCK_EVENT || tasks[i].block_reason == TASK_BLOCK_NET) &&
                (int64_t)(clock_ticks - tasks[i].event_deadline) >= 0) {
                tasks[i].block_reason = TASK_BLOCK_NONE;
                tasks[i].state = TASK_READY;
            }
        }
    }
    if (prepared && current_task < 0 && timer)
        return aether_task_idle_wake(frame);
    if (!preemption_enabled || !prepared || !timer)
        return frame;
    if ((frame->cs & 3u) != 3u) return frame;
    tasks[current_task].saved_frame = frame;
    int32_t next = select_next();
    return next < 0 ? frame : switch_to(next);
}

void aether_task_console_input_ready(void) {
    if (!prepared) return;
    for (uint32_t i = 0; i < TASK_COUNT; ++i) {
        if (tasks[i].state == TASK_BLOCKED &&
            tasks[i].block_reason == TASK_BLOCK_CONSOLE && !tasks[i].capture_output) {
            tasks[i].block_reason = TASK_BLOCK_NONE;
            tasks[i].state = TASK_READY;
            return;
        }
    }
}

void aether_task_net_input_ready(void) {
    if (!prepared) return;
    for (uint32_t i = 0; i < TASK_COUNT; ++i) {
        if (tasks[i].state == TASK_BLOCKED && tasks[i].block_reason == TASK_BLOCK_NET) {
            if (tasks[i].saved_frame) tasks[i].saved_frame->rax = 2;
            tasks[i].block_reason = TASK_BLOCK_NONE;
            tasks[i].state = TASK_READY;
        }
    }
}

struct aether_exception_frame *aether_task_idle_wake(
    struct aether_exception_frame *frame) {
    if (!prepared || current_task >= 0 || !frame ||
        (frame->cs & 3u) != 0u) return frame;
    if (aether_smp_cpu_index() != 0) idle_saved_frame = frame;
    int32_t next = select_next();
    if (next >= 0) return switch_to(next);
    if (aether_smp_cpu_index() == 0 && !task_blocks_remain())
        return switch_to(-1);
    return frame;
}

static int32_t find_handle(uint64_t handle) {
    for (uint32_t i = 0; i < TASK_COUNT; ++i)
        if (tasks[i].state != TASK_UNUSED && tasks[i].state != TASK_DEAD &&
            tasks[i].handle == handle) return (int32_t)i;
    return -1;
}

static int32_t find_child_slot(const struct task_control *parent,
                               uint64_t child_handle) {
    for (uint32_t i = 0; i < TASK_CHILD_COUNT_MAX; ++i)
        if (parent->child_handles[i] == child_handle) return (int32_t)i;
    return -1;
}

static int32_t find_free_child_slot(const struct task_control *parent) {
    for (uint32_t i = 0; i < TASK_CHILD_COUNT_MAX; ++i)
        if (parent->child_handles[i] == 0) return (int32_t)i;
    return -1;
}

static bool task_can_revoke_right(const struct task_control *task, uint32_t right) {
    if (right == AETHER_TASK_RIGHT_NET) return task->network_right;
    if (right == AETHER_TASK_RIGHT_SYSTEM_CONTROL) return task->system_control_right;
    if (right == AETHER_TASK_RIGHT_SYSTEM_TASKS) return task->system_task_list_right;
    return task_has_any_afs_right(task, right) || (task->afs_path_rights & right) != 0;
}

static void revoke_task_subtree_rights(uint32_t slot, uint32_t rights) {
    struct task_control *task = &tasks[slot];
    task->afs_rights &= ~rights;
    task->afs_path_rights &= ~rights;
    if (rights & AETHER_TASK_RIGHT_NET) task->network_right = false;
    if (rights & AETHER_TASK_RIGHT_SYSTEM_CONTROL) task->system_control_right = false;
    if (rights & AETHER_TASK_RIGHT_SYSTEM_TASKS) task->system_task_list_right = false;
    for (uint32_t i = 0; i < task->afs_file_cap_count;) {
        task->afs_file_caps[i].rights &= ~rights;
        if (task->afs_file_caps[i].rights != 0) {
            ++i;
            continue;
        }
        for (uint32_t j = i + 1u; j < task->afs_file_cap_count; ++j)
            task->afs_file_caps[j - 1u] = task->afs_file_caps[j];
        clear_bytes(&task->afs_file_caps[--task->afs_file_cap_count],
                    sizeof(task->afs_file_caps[0]));
    }
    /* Child relationships are acyclic and the fixed task pool bounds depth. */
    for (uint32_t i = 0; i < TASK_CHILD_COUNT_MAX; ++i) {
        int32_t child = find_handle(task->child_handles[i]);
        if (child >= 0 && tasks[child].parent_handle == task->handle)
            revoke_task_subtree_rights((uint32_t)child, rights);
    }
}

/* Called under the kernel lock. Each thread has its own saved registers and
   guarded stack while the address space is reference counted. */
static int64_t create_user_thread(struct task_control *parent, uint64_t entry,
                                  uint64_t arg1, uint64_t pages, uint64_t arg2) {
    if (pages == 0 || pages > TASK_STACK_PAGES_MAX)
        return -(int64_t)AETHER_SYSERR_EINVAL;
    uint64_t flags = 0;
    if (!aether_vm_space_translate(&parent->memory->space, entry, 0, &flags) ||
        !(flags & AETHER_VM_USER) || (flags & AETHER_VM_NX))
        return -(int64_t)AETHER_SYSERR_EFAULT;
    int32_t child_slot = find_free_child_slot(parent);
    uint32_t slot = 2;
    while (slot < TASK_COUNT && tasks[slot].state != TASK_UNUSED &&
           tasks[slot].state != TASK_DEAD) ++slot;
    if (child_slot < 0 || slot == TASK_COUNT || next_aex_handle >= UINT64_MAX - 1u)
        return -(int64_t)AETHER_SYSERR_EAGAIN;
    struct task_control *thread = &tasks[slot];
    if (thread->state == TASK_DEAD && !cleanup_task(thread)) {
        cleanup_succeeded = false;
        return -(int64_t)AETHER_SYSERR_EIO;
    }
    clear_bytes(thread, sizeof(*thread));
    aether_fpu_state_init(&thread->fpu);
    thread->handle = ++next_aex_handle;
    thread->parent_handle = parent->handle;
    thread->memory = parent->memory;
    ++thread->memory->references;
    thread->afs_rights = parent->afs_rights;
    thread->network_right = parent->network_right;
    thread->system_control_right = parent->system_control_right;
    thread->system_task_list_right = parent->system_task_list_right;
    thread->afs_file_cap_count = parent->afs_file_cap_count;
    for (uint32_t i = 0; i < thread->afs_file_cap_count; ++i)
        thread->afs_file_caps[i] = parent->afs_file_caps[i];
    thread->afs_path_rights = parent->afs_path_rights;
    for (uint32_t i = 0; i <= AETHER_SYSCALL_MAX_AFS_PATH; ++i)
        thread->afs_path[i] = parent->afs_path[i];
    uint64_t base = TASK_THREAD_STACK_BASE + slot * TASK_THREAD_STACK_STRIDE;
    if (!aether_vm_space_region_add(&thread->memory->space, base, pages,
                                    AETHER_VM_WRITE, 1, 1)) goto fail;
    thread->stack_base = base;
    for (uint32_t i = 0; i < pages; ++i) {
        uint64_t page = aether_page_alloc();
        if (!page) goto fail;
        thread->stack_pages[thread->stack_page_count++] = page;
        clear_bytes((void *)(uintptr_t)page, AETHER_VM_PAGE_SIZE);
        if (!aether_vm_space_map_page(&thread->memory->space,
                base + i * AETHER_VM_PAGE_SIZE, page, AETHER_VM_WRITE)) goto fail;
    }
    /* System V x86-64 function entry expects RSP mod 16 == 8. */
    uint64_t *last = (uint64_t *)(uintptr_t)thread->stack_pages[pages - 1u];
    last[AETHER_VM_PAGE_SIZE / sizeof(*last) - 1u] = 0;
    thread->entry = entry;
    thread->user_stack = base + pages * AETHER_VM_PAGE_SIZE - 8u;
    uintptr_t top = (uintptr_t)(thread->kernel_stack + sizeof(thread->kernel_stack));
    thread->saved_frame = (struct aether_exception_frame *)(top - sizeof(*thread->saved_frame));
    clear_bytes(thread->saved_frame, sizeof(*thread->saved_frame));
    thread->saved_frame->rip = entry;
    thread->saved_frame->rdi = arg1;
    thread->saved_frame->rsi = arg2;
    thread->saved_frame->cs = 0x2bu;
    thread->saved_frame->rflags = user_interrupts_enabled ? 0x202u : 0x2u;
    thread->saved_frame->user_rsp = thread->user_stack;
    thread->saved_frame->user_ss = 0x33u;
    parent->child_handles[child_slot] = thread->handle;
    thread->state = TASK_READY;
    return (int64_t)thread->handle;
fail:
    if (!cleanup_task(thread)) cleanup_succeeded = false;
    else clear_bytes(thread, sizeof(*thread));
    return -(int64_t)AETHER_SYSERR_ENOMEM;
}

static bool task_can_send_to(const struct task_control *sender,
                             uint64_t receiver_handle) {
    if (receiver_handle == sender->peer_handle ||
        receiver_handle == sender->parent_handle ||
        find_child_slot(sender, receiver_handle) >= 0) return true;
    for (uint32_t i = 0; i < sender->ipc_send_cap_count; ++i)
        if (sender->ipc_send_handles[i] == receiver_handle) return true;
    return false;
}

static void task_revoke_ipc_target(uint64_t target_handle) {
    if (target_handle == 0) return;
    for (uint32_t task_index = 0; task_index < TASK_COUNT; ++task_index) {
        struct task_control *task = &tasks[task_index];
        uint32_t kept = 0;
        for (uint32_t i = 0; i < task->ipc_send_cap_count; ++i) {
            if (task->ipc_send_handles[i] != target_handle)
                task->ipc_send_handles[kept++] = task->ipc_send_handles[i];
        }
        for (uint32_t i = kept; i < task->ipc_send_cap_count; ++i)
            task->ipc_send_handles[i] = 0;
        task->ipc_send_cap_count = kept;
    }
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
        if (task_blocks_remain() || aether_smp_cpu_index() != 0) {
            /* AP idle frames live on their private startup stacks. The BSP
               uses its synthetic idle frame on a dedicated stack. */
            if (aether_smp_cpu_index() == 0) prepare_idle_frame();
#if AETHER_TEST_INPUT_BLOCK == 1
            static const char marker[] = "AETHER TEST KERNEL IDLE\n";
            for (size_t i = 0; i < sizeof(marker) - 1u; ++i)
                task_console_putc(marker[i]);
#endif
            aether_vm_activate_kernel();
            if (current_task >= 0 && tasks[current_task].state == TASK_DEAD)
                cleanup_succeeded = cleanup_task(&tasks[current_task]) && cleanup_succeeded;
            current_task = -1;
            return idle_saved_frame;
        }
        aether_vm_activate_kernel();
        for (uint32_t i = 0; i < TASK_COUNT; ++i)
            cleanup_succeeded = cleanup_task(&tasks[i]) && cleanup_succeeded;
        passed = tasks[0].state == TASK_DEAD && tasks[1].state == TASK_DEAD &&
                 task_switches >= 4u && cleanup_succeeded;
        prepared = false;
        preemption_enabled = false;
        current_task = -1;
        return 0;
    }
    if (current_task >= 0 && tasks[current_task].state == TASK_DEAD) {
        if (!aether_vm_space_activate(&tasks[next].memory->space)) return 0;
        if (!cleanup_task(&tasks[current_task])) return 0;
    } else if (!aether_vm_space_activate(&tasks[next].memory->space)) {
        return 0;
    }
    current_task = next;
    tasks[next].state = TASK_RUNNING;
    record_running_tasks();
    ++task_switches;
    return tasks[next].saved_frame;
}

static void wake_send_waiters(uint64_t receiver, uint64_t sender) {
    for (uint32_t i = 0; i < TASK_COUNT; ++i) {
        struct task_control *task = &tasks[i];
        if (task->state == TASK_BLOCKED && task->block_reason == TASK_BLOCK_SEND &&
            task->waiting_send_handle == receiver && (!sender || task->handle == sender)) {
            task->waiting_send_handle = 0;
            task->block_reason = TASK_BLOCK_NONE;
            task->state = TASK_READY;
        }
    }
}

static void task_record_exit(struct task_control *task, uint64_t exit_value) {
    if (task->storage.active) {
        if (task->storage.writing) aether_afs_write_cancel(task->handle);
        aether_block_async_cancel(task->handle);
        if (!aether_block_sector_count()) aether_afs_device_failed();
        clear_bytes(&task->storage, sizeof(task->storage));
        aether_task_storage_ready();
    }
    wake_send_waiters(task->handle, 0);
    task_revoke_ipc_target(task->handle);
    if (task->handle != 0) aether_keyboard_discard_owner(task->handle);
    if (task->handle != 0) aether_mouse_discard_owner(task->handle);
    if (!release_graphics_surface(task)) cleanup_succeeded = false;
    clear_bytes(&task->mailbox, sizeof(task->mailbox));
    task->exit_value = exit_value;
    if (task->executable) {
        ++aex_completed_count;
        if (exit_value != TASK_AEX_EXIT_MARKER) {
            aex_exits_valid = false;
            if (aex_first_bad_exit == 0) aex_first_bad_exit = exit_value;
        }
    }
    task->state = TASK_DEAD;
    bool keep_zombie = false;
    if (task->parent_handle != 0) {
        int32_t parent = find_handle(task->parent_handle);
        int32_t child_slot = parent >= 0 ?
            find_child_slot(&tasks[parent], task->handle) : -1;
        if (parent >= 0 && child_slot >= 0) {
            if (tasks[parent].state == TASK_BLOCKED &&
                tasks[parent].block_reason == TASK_BLOCK_EVENT && tasks[parent].saved_frame) {
                tasks[parent].saved_frame->rax = 2;
                tasks[parent].state = TASK_READY;
                tasks[parent].block_reason = TASK_BLOCK_NONE;
            }
            if (tasks[parent].state == TASK_BLOCKED &&
                tasks[parent].block_reason == TASK_BLOCK_CHILD &&
                tasks[parent].waiting_child_handle == task->handle &&
                tasks[parent].saved_frame) {
                tasks[parent].saved_frame->rax = task->exit_value;
                tasks[parent].state = TASK_READY;
                tasks[parent].block_reason = TASK_BLOCK_NONE;
                tasks[parent].waiting_child_handle = 0;
                tasks[parent].child_handles[child_slot] = 0;
            } else {
                task->state = TASK_ZOMBIE;
                keep_zombie = true;
            }
        }
        if (!keep_zombie) task->parent_handle = 0;
    }
    for (uint32_t slot = 0; slot < TASK_CHILD_COUNT_MAX; ++slot) {
        uint64_t child_handle = task->child_handles[slot];
        if (child_handle == 0) continue;
        int32_t child = find_handle(child_handle);
        if (child >= 0) {
            tasks[child].parent_handle = 0;
            if (tasks[child].stream_output) {
                tasks[child].stream_broken = true;
                tasks[child].input.closed = true;
                if (tasks[child].state == TASK_BLOCKED &&
                    (tasks[child].block_reason == TASK_BLOCK_OUTPUT ||
                     tasks[child].block_reason == TASK_BLOCK_CONSOLE)) {
                    tasks[child].state = TASK_READY;
                    tasks[child].block_reason = TASK_BLOCK_NONE;
                }
            }
            if (tasks[child].state == TASK_ZOMBIE) {
                tasks[child].state = TASK_DEAD;
                cleanup_succeeded = cleanup_task(&tasks[child]) &&
                                     cleanup_succeeded;
            }
        }
        task->child_handles[slot] = 0;
    }
}

struct aether_exception_frame *aether_task_fault(struct aether_exception_frame *frame) {
    if (!prepared || current_task < 0 || !frame || (frame->cs & 3u) != 3u) return 0;
    tasks[current_task].saved_frame = frame;
    uint64_t result = tasks[current_task].terminate_requested ? AETHER_TASK_EXIT_TERMINATED :
        (UINT64_C(0xffff000000000000) | frame->vector);
    task_record_exit(&tasks[current_task], result);
    return switch_to(select_next());
}

static struct aether_exception_frame *storage_finish(struct task_control *task,
    struct aether_exception_frame *frame, int64_t result) {
    if (task->storage.writing) aether_afs_write_cancel(task->handle);
    aether_block_async_cancel(task->handle);
    if (!aether_block_sector_count()) aether_afs_device_failed();
    clear_bytes(&task->storage, sizeof(task->storage));
    aether_task_storage_ready();
    frame->rax = (uint64_t)result;
    return frame;
}

static struct aether_exception_frame *storage_block(struct task_control *task,
    struct aether_exception_frame *frame, uint64_t syscall_number) {
    frame->rax = syscall_number;
    frame->rip -= 2u; /* Re-enter int 0x80 when this task is ready. */
    task->block_reason = TASK_BLOCK_STORAGE;
    task->state = TASK_BLOCKED;
    aether_task_storage_ready(); /* A cached block may already be complete. */
    return switch_to(select_next());
}

/* Restart the syscall instruction after each completion. The kernel keeps
   the validated arguments and extent, so user memory cannot change the plan. */
static struct aether_exception_frame *storage_read_resume(struct task_control *task,
    struct aether_exception_frame *frame) {
    struct storage_operation *read = &task->storage;
    if ((int64_t)(clock_ticks - read->deadline) >= 0)
        return storage_finish(task, frame, -(int64_t)AETHER_SYSERR_EIO);
    if (read->generation != aether_afs_generation())
        return storage_finish(task, frame, -(int64_t)AETHER_SYSERR_EAGAIN);
    if (!user_range(task, read->target, read->total, true))
        return storage_finish(task, frame, -(int64_t)AETHER_SYSERR_EFAULT);
    if (read->submitted) {
        int result = aether_block_async_take(task->handle, read->within,
            (void *)(uintptr_t)(read->target + read->progress), read->chunk);
        if (result < 0)
            return storage_finish(task, frame, -(int64_t)AETHER_SYSERR_EIO);
        if (result > 0) {
            uint64_t position = read->offset + read->progress;
            uint64_t last_block = (position + read->chunk - 1u) / 4096u;
            bool one_block = read->within + read->chunk <= 4096u;
            read->progress += read->chunk;
            read->submitted = false;
            if (one_block && last_block < (read->file_size - 1u) / 4096u)
                (void)aether_block_prefetch((read->extent + last_block + 1u) * 8u, 8);
            aether_task_storage_ready();
            if (read->progress == read->total)
                return storage_finish(task, frame, read->total);
        }
    }
    if (!read->submitted) {
        uint64_t position = read->offset + read->progress;
        read->within = (uint32_t)(position % 4096u);
        read->chunk = 4u * 4096u - read->within;
        if (read->chunk > read->total - read->progress)
            read->chunk = read->total - read->progress;
        uint64_t sector = (read->extent + position / 4096u) * 8u;
        size_t sectors = ((size_t)read->within + read->chunk + 4095u) / 4096u * 8u;
        int result = aether_block_async_start(task->handle, sector, sectors);
        if (result < 0)
            return storage_finish(task, frame, -(int64_t)AETHER_SYSERR_EIO);
        read->submitted = result > 0;
    }
    return storage_block(task, frame, AETHER_SYSCALL_AFS_READ);
}

static struct aether_exception_frame *storage_write_resume(struct task_control *task,
    struct aether_exception_frame *frame) {
    if ((int64_t)(clock_ticks - task->storage.deadline) >= 0)
        return storage_finish(task, frame, -(int64_t)AETHER_SYSERR_EIO);
    int result = aether_afs_write_step(task->handle);
    if (result < 0) return storage_finish(task, frame, -(int64_t)AETHER_SYSERR_EIO);
    if (result > 0) return storage_finish(task, frame, task->storage.total);
    /* Each completed request starts a new device timeout. */
    task->storage.deadline = clock_ticks + 1000u;
    return storage_block(task, frame, AETHER_SYSCALL_AFS_WRITE);
}

static bool syscall_uses_afs(uint64_t number) {
    return number == AETHER_SYSCALL_AFS_READ || number == AETHER_SYSCALL_AFS_WRITE ||
        number == AETHER_SYSCALL_AFS_RENAME || number == AETHER_SYSCALL_AFS_DELETE ||
        number == AETHER_SYSCALL_AFS_PATH_READ || number == AETHER_SYSCALL_AFS_PATH_LIST ||
        number == AETHER_SYSCALL_AFS_MKDIR || number == AETHER_SYSCALL_AFS_PATH_WRITE ||
        number == AETHER_SYSCALL_AFS_PATH_RENAME || number == AETHER_SYSCALL_AFS_PATH_DELETE ||
        number == AETHER_SYSCALL_AFS_LIST || number == AETHER_SYSCALL_AFS_SPACE ||
        number == AETHER_SYSCALL_TASK_CREATE ||
        number == AETHER_SYSCALL_TASK_CREATE_WITH_RIGHTS ||
        number == AETHER_SYSCALL_TASK_CREATE_WITH_CAPS ||
        number == AETHER_SYSCALL_TASK_CREATE_WITH_CAPS_AND_ARGS ||
        number == AETHER_SYSCALL_TASK_CREATE_WITH_PATH_CAP ||
        number == AETHER_SYSCALL_TASK_CREATE_WITH_ARGS ||
        number == AETHER_SYSCALL_TASK_CREATE_CAPTURE ||
        number == AETHER_SYSCALL_TASK_CREATE_STREAM;
}

/* Loading an executable reads its file synchronously while holding the lock.
   Wait for the shared block slot before starting that read. */
static bool syscall_loads_aex(uint64_t number) {
    return number == AETHER_SYSCALL_TASK_CREATE ||
        number == AETHER_SYSCALL_TASK_CREATE_WITH_RIGHTS ||
        number == AETHER_SYSCALL_TASK_CREATE_WITH_CAPS ||
        number == AETHER_SYSCALL_TASK_CREATE_WITH_CAPS_AND_ARGS ||
        number == AETHER_SYSCALL_TASK_CREATE_WITH_PATH_CAP ||
        number == AETHER_SYSCALL_TASK_CREATE_WITH_ARGS ||
        number == AETHER_SYSCALL_TASK_CREATE_CAPTURE ||
        number == AETHER_SYSCALL_TASK_CREATE_STREAM;
}

/* Retry an int 0x80 after the condition that blocked it changes. */
static struct aether_exception_frame *stream_block(struct task_control *task,
    struct aether_exception_frame *frame, enum task_block_reason reason) {
    if (frame->rip < 2u || !user_range(task, frame->rip - 2u, 2u, false)) {
        frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
        return frame;
    }
    const volatile uint8_t *instruction = (const volatile uint8_t *)(uintptr_t)(frame->rip - 2u);
    if (instruction[0] != 0xcdu || instruction[1] != 0x80u) {
        frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
        return frame;
    }
    task->block_reason = reason;
    task->state = TASK_BLOCKED;
    frame->rip -= 2u;
    return switch_to(select_next());
}

struct aether_exception_frame *aether_task_dispatch(
    struct aether_exception_frame *frame) {
    if (!prepared || current_task < 0 || !frame || frame->vector != 128u ||
        (frame->cs & 3u) != 3u) return 0;
    struct task_control *current = &tasks[current_task];
    record_user_cpu();
    current->saved_frame = frame;
    if (current->terminate_requested) {
        task_record_exit(current, AETHER_TASK_EXIT_TERMINATED);
        return switch_to(select_next());
    }
    uint64_t syscall_number = frame->rax;
    /* A transaction owns AFS metadata until its journal is published. Wait
       before any syscall that could read or modify that metadata. */
    if (user_interrupts_enabled && syscall_uses_afs(syscall_number)) {
        bool other_writer = aether_afs_write_busy() && !aether_afs_write_owned(current->handle);
        bool needs_driver = syscall_number == AETHER_SYSCALL_AFS_WRITE ||
                            syscall_number == AETHER_SYSCALL_AFS_RENAME ||
                            syscall_number == AETHER_SYSCALL_AFS_DELETE ||
                            syscall_number == AETHER_SYSCALL_AFS_PATH_LIST ||
                            syscall_number == AETHER_SYSCALL_AFS_PATH_READ ||
                            syscall_number == AETHER_SYSCALL_AFS_PATH_WRITE ||
                            syscall_number == AETHER_SYSCALL_AFS_PATH_RENAME ||
                            syscall_number == AETHER_SYSCALL_AFS_PATH_DELETE ||
                            syscall_number == AETHER_SYSCALL_AFS_MKDIR ||
                            syscall_loads_aex(syscall_number);
        bool need_driver = needs_driver &&
            !aether_afs_write_owned(current->handle) &&
            !aether_block_async_available(current->handle);
        if (current->fs_wait && (int64_t)(clock_ticks - current->fs_wait_deadline) >= 0) {
            current->fs_wait = current->fs_wait_driver = false;
            if (current->storage.active)
                return storage_finish(current, frame, -(int64_t)AETHER_SYSERR_EIO);
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
            return frame;
        }
        if (other_writer || need_driver) {
            if (!current->fs_wait) current->fs_wait_deadline = clock_ticks + 10000u;
            current->fs_wait = true;
            current->fs_wait_driver = needs_driver;
            return storage_block(current, frame, syscall_number);
        }
        current->fs_wait = current->fs_wait_driver = false;
        if (!aether_afs_recover_if_needed()) {
            if (current->storage.active)
                return storage_finish(current, frame, -(int64_t)AETHER_SYSERR_EIO);
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
            return frame;
        }
    }
    switch (syscall_number) {
    case AETHER_SYSCALL_TLS_GET:
        frame->rax = current->tls_base;
        return frame;
    case AETHER_SYSCALL_TLS_SET: {
        uint64_t base = frame->rdi, mapping = frame->rsi;
        uint64_t size = mapping_size(current->memory, mapping);
        if (current->tls_mapping && current->tls_mapping != mapping) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBUSY;
        } else if ((base && !user_range(current, base, 1, true)) ||
                   (mapping && (!size || base < mapping || base - mapping >= size))) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        } else if (mapping && mapping != current->tls_mapping &&
                   mapping_is_tls_owned(current->memory, mapping)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBUSY;
        } else {
            current->tls_base = base;
            current->tls_mapping = mapping;
            frame->rax = 0;
        }
        return frame;
    }
    case AETHER_SYSCALL_FUTEX_WAIT:
    case AETHER_SYSCALL_FUTEX_WAKE: {
        uint64_t address = frame->rdi;
        if (address & (sizeof(uint32_t) - 1u)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
        } else if (!user_range(current, address, sizeof(uint32_t), true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        } else if (syscall_number == AETHER_SYSCALL_FUTEX_WAKE) {
            frame->rax = wake_futex(current->memory, address, address + sizeof(uint32_t),
                                     frame->rsi, 0);
        } else if (frame->rsi > UINT32_MAX) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
        } else if (__atomic_load_n((uint32_t *)(uintptr_t)address, __ATOMIC_ACQUIRE) !=
                   (uint32_t)frame->rsi) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN;
        } else {
            current->waiting_futex = address;
            current->block_reason = TASK_BLOCK_FUTEX;
            current->state = TASK_BLOCKED;
            frame->rax = 0;
            return switch_to(select_next());
        }
        return frame;
    }
    case AETHER_SYSCALL_MEMORY_MAP:
        frame->rax = (uint64_t)aether_user_memory_map(&current->memory->dynamic,
                                                       &current->memory->space, frame->rdi);
        return frame;
    case AETHER_SYSCALL_MEMORY_UNMAP: {
        uint64_t base = frame->rdi, size = mapping_size(current->memory, base);
        if (mapping_is_tls_owned(current->memory, base)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBUSY;
            return frame;
        }
        int64_t result = aether_user_memory_unmap(&current->memory->dynamic,
                                                    &current->memory->space, base);
        if (result == 0 && size)
            (void)wake_futex(current->memory, base, base + size, UINT64_MAX,
                             -(int64_t)AETHER_SYSERR_EFAULT);
        frame->rax = (uint64_t)result;
        return frame;
    }
    case AETHER_SYSCALL_THREAD_CREATE:
        frame->rax = (uint64_t)create_user_thread(current, frame->rdi, frame->rsi,
                                                  frame->rdx, frame->r10);
        return frame;
    case AETHER_SYSCALL_WAIT_EVENT: {
        uint64_t delay = frame->rdi;
        if (delay > 1000u) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
            return frame;
        }
        if (current->mailbox.count) { frame->rax = 1; return frame; }
        for (uint32_t i = 0; i < TASK_CHILD_COUNT_MAX; ++i) {
            int32_t child = find_handle(current->child_handles[i]);
            if (child >= 0 && tasks[child].state == TASK_ZOMBIE) {
                frame->rax = 2; return frame;
            }
        }
        frame->rax = 0;
        if (!delay) return frame;
        current->event_deadline = clock_ticks + delay;
        current->block_reason = TASK_BLOCK_EVENT;
        current->state = TASK_BLOCKED;
        return switch_to(select_next());
    }
    case AETHER_SYSCALL_CLOCK_TICKS:
        frame->rax = clock_ticks;
        return frame;
    case AETHER_SYSCALL_CLOCK_UTC:
        frame->rax = aether_rtc_utc(clock_ticks);
        return frame;
    case AETHER_SYSCALL_RANDOM: {
        uint64_t length = frame->rsi;
        if (length > AETHER_RANDOM_MAX) frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
        else if (!length) frame->rax = 0;
        else if (!user_range(current, frame->rdi, length, true))
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        else {
            uint8_t bytes[AETHER_RANDOM_MAX];
            if (!aether_random_available()) frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_ENODEV;
            else if (!aether_random_fill(bytes, (size_t)length))
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN;
            else {
                volatile uint8_t *target = (volatile uint8_t *)(uintptr_t)frame->rdi;
                for (size_t i = 0; i < length; ++i) target[i] = bytes[i];
                frame->rax = length;
            }
            for (size_t i = 0; i < sizeof(bytes); ++i) ((volatile uint8_t *)bytes)[i] = 0;
        }
        return frame;
    }
    case AETHER_SYSCALL_ABI_VERSION_GET:
        frame->rax = AETHER_SYSCALL_ABI_VERSION;
        return frame;
    case AETHER_SYSCALL_CONSOLE_WRITE: {
        uint64_t length = frame->rsi;
        if (length > AETHER_SYSCALL_MAX_WRITE) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
        } else if (!user_range(current, frame->rdi, length, false)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        } else {
            const volatile char *buffer = (const volatile char *)(uintptr_t)frame->rdi;
            if (current->stream_output && current->stream_broken) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EPIPE;
            } else if (current->stream_output &&
                       length > AETHER_TASK_CAPTURE_CAPACITY - current->capture_count) {
                return stream_block(current, frame, TASK_BLOCK_OUTPUT);
            } else if (current->capture_output) {
                uint64_t written = 0;
                while (written < length && current->capture_count < AETHER_TASK_CAPTURE_CAPACITY) {
                    uint32_t at = (current->capture_head + current->capture_count) % AETHER_TASK_CAPTURE_CAPACITY;
                    current->capture_bytes[at] = (uint8_t)buffer[written++];
                    ++current->capture_count;
                }
                if (written < length) current->capture_overflow = true;
                frame->rax = written;
            } else {
                for (uint64_t i = 0; i < length; ++i) task_console_putc(buffer[i]);
                frame->rax = length;
            }
        }
        return frame;
    }
    case AETHER_SYSCALL_CONSOLE_READ:
    case AETHER_SYSCALL_CONSOLE_READ_INTERRUPTIBLE: {
        uint64_t capacity = frame->rsi;
        if (capacity > AETHER_SYSCALL_MAX_READ) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
        } else if (capacity == 0) {
            frame->rax = 0;
        } else if (!user_range(current, frame->rdi, capacity, true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        } else {
            volatile char *buffer = (volatile char *)(uintptr_t)frame->rdi;
            uint64_t length = current->console_read_active ?
                current->console_read_length : 0u;
            current->console_read_interruptible =
                syscall_number == AETHER_SYSCALL_CONSOLE_READ_INTERRUPTIBLE;
            current->console_read_active = true;
            while (length < capacity) {
                /* Defer IPC until the current line has been submitted. */
                if (current->console_read_interruptible && length == 0 &&
                    current->mailbox.count) {
                    current->console_read_active = false;
                    current->console_read_length = 0;
                    frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN;
                    return frame;
                }
                uint8_t value = 0;
                bool have_input = false;
                if (current->capture_output) {
                    have_input = aether_task_input_read(&current->input, &value);
                    if (!have_input && current->input.closed) break;
                } else {
                    have_input = aether_uart_try_read_byte(&value);
                    if (!have_input && graphics_foreground_task() < 0)
                        have_input = aether_keyboard_try_read_byte(0, &value);
                }
                if (!have_input) {
                    if (frame->rip < 2u ||
                        !user_range(current, frame->rip - 2u, 2u, false)) {
                        current->console_read_active = false;
                        current->console_read_length = 0;
                        frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
                        return frame;
                    }
                    const volatile uint8_t *instruction =
                        (const volatile uint8_t *)(uintptr_t)(frame->rip - 2u);
                    if (instruction[0] != 0xcdu || instruction[1] != 0x80u) {
                        current->console_read_active = false;
                        current->console_read_length = 0;
                        frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
                        return frame;
                    }
                    current->console_read_length = (uint16_t)length;
                    current->block_reason = TASK_BLOCK_CONSOLE;
                    current->state = TASK_BLOCKED;
                    frame->rip -= 2u;
                    return switch_to(select_next());
                }
                if (value == '\r' || value == '\n') {
                    if (!current->capture_output) task_console_putc('\n');
                    break;
                }
                if (value == 8u || value == 127u) {
                    if (length != 0) {
                        --length;
                        current->console_read_length = (uint16_t)length;
                        if (!current->capture_output) {
                            task_console_putc('\b');
                            task_console_putc(' ');
                            task_console_putc('\b');
                        }
                    }
                    continue;
                }
                buffer[length++] = (char)value;
                current->console_read_length = (uint16_t)length;
                if (!current->capture_output) task_console_putc((char)value);
            }
            current->console_read_active = false;
            current->console_read_length = 0;
            frame->rax = length;
        }
        return frame;
    }
    case AETHER_SYSCALL_YIELD: {
        frame->rax = 0;
        int32_t next = select_next();
        return next < 0 ? frame : switch_to(next);
    }
    case AETHER_SYSCALL_IPC_SEND:
    case AETHER_SYSCALL_IPC_SEND_BLOCKING: {
        int32_t receiver = find_handle(frame->rdi);
        uint64_t length = frame->rdx;
        if (receiver < 0 || tasks[receiver].state == TASK_ZOMBIE ||
            !task_can_send_to(current, frame->rdi)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
        } else if (length > AETHER_SYSCALL_MAX_MESSAGE) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
        } else if (!user_range(current, frame->rsi, length, false)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        } else if (tasks[receiver].mailbox.count >= AETHER_IPC_QUEUE_CAPACITY) {
            if (syscall_number != AETHER_SYSCALL_IPC_SEND_BLOCKING) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN;
            } else if (frame->rip < 2u || !user_range(current, frame->rip - 2u, 2u, false)) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
            } else {
                const volatile uint8_t *instruction =
                    (const volatile uint8_t *)(uintptr_t)(frame->rip - 2u);
                if (instruction[0] != 0xcdu || instruction[1] != 0x80u) {
                    frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
                    return frame;
                }
                current->waiting_send_handle = frame->rdi;
                current->block_reason = TASK_BLOCK_SEND;
                current->state = TASK_BLOCKED;
                frame->rip -= 2u;
                return switch_to(select_next());
            }
        } else {
            struct aether_ipc_queue *box = &tasks[receiver].mailbox;
            const volatile uint8_t *source = (const volatile uint8_t *)(uintptr_t)frame->rsi;
            if (!aether_ipc_queue_push(box, current->handle, source, (size_t)length)) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN;
                return frame;
            }
            if (tasks[receiver].state == TASK_BLOCKED &&
                (tasks[receiver].block_reason == TASK_BLOCK_IPC ||
                 tasks[receiver].block_reason == TASK_BLOCK_EVENT ||
                 tasks[receiver].block_reason == TASK_BLOCK_NET ||
                 (tasks[receiver].block_reason == TASK_BLOCK_CONSOLE &&
                  tasks[receiver].console_read_interruptible &&
                  tasks[receiver].console_read_length == 0))) {
                if (tasks[receiver].block_reason == TASK_BLOCK_EVENT && tasks[receiver].saved_frame)
                    tasks[receiver].saved_frame->rax = 1;
                tasks[receiver].block_reason = TASK_BLOCK_NONE;
                tasks[receiver].state = TASK_READY;
                ++ipc_wake_count;
            }
            frame->rax = length;
        }
        return frame;
    }
    case AETHER_SYSCALL_IPC_RECEIVE:
    case AETHER_SYSCALL_IPC_RECEIVE_BLOCKING:
    case AETHER_SYSCALL_IPC_RECEIVE_FROM:
    case AETHER_SYSCALL_IPC_RECEIVE_BLOCKING_FROM: {
        uint64_t capacity = frame->rsi;
        bool blocking = syscall_number == AETHER_SYSCALL_IPC_RECEIVE_BLOCKING ||
                        syscall_number == AETHER_SYSCALL_IPC_RECEIVE_BLOCKING_FROM;
        bool include_sender = syscall_number == AETHER_SYSCALL_IPC_RECEIVE_FROM ||
                              syscall_number == AETHER_SYSCALL_IPC_RECEIVE_BLOCKING_FROM;
        if (capacity > AETHER_SYSCALL_MAX_MESSAGE) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
        } else if (!user_range(current, frame->rdi, capacity, true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        } else if (include_sender &&
                   !user_range(current, frame->rdx, sizeof(uint64_t), true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        } else if (include_sender && capacity != 0 &&
                   frame->rdx < frame->rdi + capacity &&
                   frame->rdi < frame->rdx + sizeof(uint64_t)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
        } else if (!current->mailbox.count) {
            if (!blocking) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN;
            } else if (frame->rip < 2u ||
                       !user_range(current, frame->rip - 2u, 2u, false)) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
            } else {
                const volatile uint8_t *instruction =
                    (const volatile uint8_t *)(uintptr_t)(frame->rip - 2u);
                if (instruction[0] != 0xcdu || instruction[1] != 0x80u) {
                    frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
                    return frame;
                }
                current->block_reason = TASK_BLOCK_IPC;
                current->state = TASK_BLOCKED;
                ++ipc_block_count;
                frame->rip -= 2u;
                return switch_to(select_next());
            }
        } else if (aether_ipc_queue_front(&current->mailbox)->length > capacity) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
        } else {
            const struct aether_ipc_message *message = aether_ipc_queue_front(&current->mailbox);
            volatile uint8_t *target = (volatile uint8_t *)(uintptr_t)frame->rdi;
            for (uint32_t i = 0; i < message->length; ++i) target[i] = message->bytes[i];
            if (include_sender) {
                volatile uint8_t *sender_target =
                    (volatile uint8_t *)(uintptr_t)frame->rdx;
                const uint8_t *sender_source =
                    (const uint8_t *)&message->sender;
                for (size_t i = 0; i < sizeof(uint64_t); ++i)
                    sender_target[i] = sender_source[i];
            }
            frame->rax = message->length;
            aether_ipc_queue_pop(&current->mailbox);
            wake_send_waiters(current->handle, 0);
        }
        return frame;
    }
    case AETHER_SYSCALL_IPC_REVOKE: {
        uint64_t sender_handle = frame->rdi, receiver_handle = frame->rsi;
        int32_t sender = find_handle(sender_handle), receiver = find_handle(receiver_handle);
        if (sender == receiver || sender < 0 || receiver < 0 ||
            find_child_slot(current, sender_handle) < 0 ||
            find_child_slot(current, receiver_handle) < 0) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
            return frame;
        }
        struct task_control *task = &tasks[sender];
        wake_send_waiters(receiver_handle, sender_handle);
        for (uint32_t i = 0; i < task->ipc_send_cap_count; ++i) {
            if (task->ipc_send_handles[i] != receiver_handle) continue;
            for (uint32_t j = i + 1u; j < task->ipc_send_cap_count; ++j)
                task->ipc_send_handles[j - 1u] = task->ipc_send_handles[j];
            task->ipc_send_handles[--task->ipc_send_cap_count] = 0;
            break;
        }
        frame->rax = 0;
        return frame;
    }
    case AETHER_SYSCALL_IPC_GRANT: {
        uint64_t sender_handle = frame->rdi;
        uint64_t receiver_handle = frame->rsi;
        int32_t sender = find_handle(sender_handle);
        int32_t receiver = find_handle(receiver_handle);
        if (sender == receiver || sender < 0 || receiver < 0 ||
            find_child_slot(current, sender_handle) < 0 ||
            find_child_slot(current, receiver_handle) < 0) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
        } else if (tasks[sender].state != TASK_READY &&
                   tasks[sender].state != TASK_RUNNING &&
                   tasks[sender].state != TASK_BLOCKED) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBUSY;
        } else if (tasks[receiver].state != TASK_READY &&
                   tasks[receiver].state != TASK_RUNNING &&
                   tasks[receiver].state != TASK_BLOCKED) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBUSY;
        } else {
            struct task_control *sender_task = &tasks[sender];
            bool already_granted = false;
            for (uint32_t i = 0; i < sender_task->ipc_send_cap_count; ++i)
                already_granted = already_granted ||
                    sender_task->ipc_send_handles[i] == receiver_handle;
            if (already_granted) {
                frame->rax = 0;
            } else if (sender_task->ipc_send_cap_count >= TASK_IPC_SEND_CAPS_MAX) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN;
            } else {
                sender_task->ipc_send_handles[sender_task->ipc_send_cap_count++] =
                    receiver_handle;
                frame->rax = 0;
            }
        }
        return frame;
    }
    case AETHER_SYSCALL_IPC_PEER_ALIVE: {
        uint64_t peer_handle = frame->rdi;
        int32_t peer = find_handle(peer_handle);
        bool explicitly_granted = false;
        for (uint32_t i = 0; i < current->ipc_send_cap_count; ++i)
            explicitly_granted = explicitly_granted ||
                current->ipc_send_handles[i] == peer_handle;
        if (peer < 0 || !explicitly_granted ||
            (tasks[peer].state != TASK_READY &&
             tasks[peer].state != TASK_RUNNING &&
             tasks[peer].state != TASK_BLOCKED)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
        } else {
            frame->rax = 1;
        }
        return frame;
    }
    case AETHER_SYSCALL_NET_GET_MAC: {
        if (!current->network_right) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
        } else if (!aether_virtio_net_ready() && !aether_virtio_net_recover()) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_ENODEV;
        } else if (!user_range(current, frame->rdi, 6u, true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        } else {
            uint8_t mac[6];
            if (!aether_virtio_net_mac(mac)) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
            } else {
                volatile uint8_t *target = (volatile uint8_t *)(uintptr_t)frame->rdi;
                for (uint32_t i = 0; i < sizeof(mac); ++i) target[i] = mac[i];
                frame->rax = 0;
            }
        }
        return frame;
    }
    case AETHER_SYSCALL_NET_WAIT: {
        uint64_t delay = frame->rdi;
        if (!current->network_right) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
        } else if (delay > 1000u) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
        } else if (!aether_virtio_net_ready() && !aether_virtio_net_recover()) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_ENODEV;
        } else if (aether_virtio_net_rx_pending()) {
            frame->rax = 1;
        } else {
            frame->rax = 0;
            if (!delay || current->mailbox.count) return frame;
            /* Poll at most once per tick when MSI-X is unavailable. */
            if (!aether_virtio_net_irq_active()) delay = 1;
            current->event_deadline = clock_ticks + delay;
            current->block_reason = TASK_BLOCK_NET;
            current->state = TASK_BLOCKED;
            return switch_to(select_next());
        }
        return frame;
    }
    case AETHER_SYSCALL_NET_FRAME_SEND: {
        uint64_t length = frame->rsi;
        if (!current->network_right) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
        } else if (!aether_virtio_net_ready() && !aether_virtio_net_recover()) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_ENODEV;
        } else if (length < AETHER_ETHERNET_HEADER_SIZE) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
        } else if (length > AETHER_SYSCALL_MAX_NET_FRAME) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
        } else if (!user_range(current, frame->rdi, length, false)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        } else if (!aether_virtio_net_transmit(
                       (const void *)(uintptr_t)frame->rdi, (size_t)length)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
        } else {
            frame->rax = length;
        }
        return frame;
    }
    case AETHER_SYSCALL_NET_FRAME_RECEIVE: {
        uint64_t capacity = frame->rsi;
        if (!current->network_right) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
        } else if (!aether_virtio_net_ready() && !aether_virtio_net_recover()) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_ENODEV;
        } else if (capacity > AETHER_SYSCALL_MAX_NET_FRAME) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
        } else if (capacity == 0) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
        } else if (!user_range(current, frame->rdi, capacity, true) ||
                   !user_range(current, frame->rdx, sizeof(uint64_t), true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        } else if (frame->rdx < frame->rdi + capacity &&
                   frame->rdi < frame->rdx + sizeof(uint64_t)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
        } else {
            uint8_t received[AETHER_SYSCALL_MAX_NET_FRAME];
            size_t received_length = 0;
            if (!aether_virtio_net_receive(received, sizeof(received),
                                           &received_length)) {
                frame->rax = aether_virtio_net_ready() ?
                    (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN :
                    (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
            } else if (received_length > capacity) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
            } else {
                volatile uint8_t *target = (volatile uint8_t *)(uintptr_t)frame->rdi;
                for (size_t i = 0; i < received_length; ++i)
                    target[i] = received[i];
                uint64_t length_value = received_length;
                volatile uint8_t *length_target =
                    (volatile uint8_t *)(uintptr_t)frame->rdx;
                const uint8_t *length_source = (const uint8_t *)&length_value;
                for (size_t i = 0; i < sizeof(length_value); ++i)
                    length_target[i] = length_source[i];
                frame->rax = received_length;
            }
        }
        return frame;
    }
    case AETHER_SYSCALL_EXIT:
        task_record_exit(current, frame->rdi);
        return switch_to(select_next());
    case AETHER_SYSCALL_AFS_SPACE: {
        if (!(current->afs_rights & AETHER_TASK_RIGHT_AFS_SPACE)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            return frame;
        }
        if (!user_range(current, frame->rdi, sizeof(struct aether_afs_space_info), true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
            return frame;
        }
        struct aether_afs_space_info info;
        if (!aether_afs_get_space(&info)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
            return frame;
        }
        *(struct aether_afs_space_info *)(uintptr_t)frame->rdi = info;
        frame->rax = 0;
        return frame;
    }
    case AETHER_SYSCALL_REBOOT:
        if (!current->system_control_right) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            return frame;
        }
        aether_acpi_reboot();
    case AETHER_SYSCALL_POWEROFF:
        if (!current->system_control_right) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            return frame;
        }
        if (!aether_acpi_topology() || !aether_acpi_topology()->shutdown_supported) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_ENODEV;
            return frame;
        }
        aether_acpi_poweroff();
    case AETHER_SYSCALL_AFS_PATH_READ:
    case AETHER_SYSCALL_AFS_READ: {
        bool path_read = syscall_number == AETHER_SYSCALL_AFS_PATH_READ;
        uint64_t storage_deadline = clock_ticks + 1000u;
        if (current->storage.active) {
            if (!current->storage.deferred) return storage_read_resume(current, frame);
            if ((int64_t)(clock_ticks - current->storage.deadline) >= 0)
                return storage_finish(current, frame, -(int64_t)AETHER_SYSERR_EIO);
            if (!aether_block_async_available(current->handle))
                return storage_block(current, frame, syscall_number);
            storage_deadline = current->storage.deadline;
            clear_bytes(&current->storage, sizeof(current->storage));
        }
        if (!path_read && !task_has_any_afs_right(current, AETHER_TASK_RIGHT_AFS_READ)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            return frame;
        }
        uint64_t name_length = frame->rsi;
        uint64_t capacity = frame->r8;
        if (capacity > AETHER_SYSCALL_MAX_AFS_IO) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
            return frame;
        }
        char name[AETHER_SYSCALL_MAX_AFS_PATH + 1u];
        int64_t name_result = path_read ?
            copy_user_afs_path(current, frame->rdi, name_length, name) :
            copy_user_filename(current, frame->rdi, name_length, name);
        if (name_result != 0) {
            frame->rax = (uint64_t)name_result;
            return frame;
        }
        if (path_read && !canonical_afs_path(name)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
            return frame;
        }
        if (!(path_read ? task_has_path_right(current, name, AETHER_TASK_RIGHT_AFS_READ) :
                          task_has_afs_right(current, name, AETHER_TASK_RIGHT_AFS_READ))) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            return frame;
        }
        if (!user_range(current, frame->r10, capacity, true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
            return frame;
        }
        struct aether_afs_file file;
        if (!aether_afs_is_mounted() || !aether_block_sector_count()) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
            return frame;
        }
        /* Metadata is cached. Wait for the block slot before reading file data. */
        if (user_interrupts_enabled && (capacity || path_read) &&
            !aether_block_async_available(current->handle)) {
            current->storage.active = current->storage.deferred = true;
            current->storage.deadline = storage_deadline;
            return storage_block(current, frame, syscall_number);
        }
        int lookup = path_read ? aether_afs_path_lookup(name, &file) :
            (aether_afs_file_lookup(name, &file) ? 0 : -(int)AETHER_SYSERR_ENOENT);
        if (lookup) {
            frame->rax = (uint64_t)(int64_t)lookup;
            return frame;
        }
        if (user_interrupts_enabled && capacity && frame->rdx < file.size) {
            uint64_t extent, generation;
            if (!aether_afs_read_extent(&file, &extent, &generation)) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
                return frame;
            }
            uint64_t remaining = file.size - frame->rdx;
            current->storage = (struct storage_operation){
                .extent = extent, .generation = generation, .file_size = file.size,
                .offset = frame->rdx,
                .target = frame->r10, .deadline = storage_deadline,
                .total = (uint32_t)(remaining < capacity ? remaining : capacity),
                .active = true
            };
            return storage_read_resume(current, frame);
        }
        uint32_t bytes_read = 0;
        if (!aether_afs_file_read(&file, frame->rdx,
                (void *)(uintptr_t)frame->r10, (uint32_t)capacity, &bytes_read)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
            return frame;
        }
        frame->rax = bytes_read;
        return frame;
    }
    case AETHER_SYSCALL_AFS_PATH_LIST: {
        if (!(current->afs_rights & AETHER_TASK_RIGHT_AFS_READ)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            return frame;
        }
        if (frame->r10 > AETHER_SYSCALL_MAX_AFS_LIST) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
            return frame;
        }
        char path[AETHER_SYSCALL_MAX_AFS_PATH + 1u];
        int64_t result = copy_user_afs_path(current, frame->rdi, frame->rsi, path);
        if (!result && !user_range(current, frame->rdx, frame->r10, true))
            result = -(int64_t)AETHER_SYSERR_EFAULT;
        uint32_t bytes = 0;
        if (!result) result = aether_afs_path_list(path, (char *)(uintptr_t)frame->rdx,
                                                   (uint32_t)frame->r10, &bytes);
        frame->rax = result ? (uint64_t)result : bytes;
        return frame;
    }
    case AETHER_SYSCALL_AFS_LIST: {
        if ((current->afs_rights & AETHER_TASK_RIGHT_AFS_READ) == 0) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            return frame;
        }
        uint64_t capacity = frame->rsi;
        if (capacity > AETHER_SYSCALL_MAX_AFS_LIST) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
            return frame;
        }
        if (!user_range(current, frame->rdi, capacity, true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
            return frame;
        }
        uint32_t bytes = 0;
        if (!aether_afs_list((char *)(uintptr_t)frame->rdi,
                             (uint32_t)capacity, &bytes)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
            return frame;
        }
        frame->rax = bytes;
        return frame;
    }
    case AETHER_SYSCALL_AFS_PATH_RENAME:
    case AETHER_SYSCALL_AFS_PATH_DELETE: {
        if (current->storage.active && current->storage.writing)
            return storage_write_resume(current, frame);
        bool rename = syscall_number == AETHER_SYSCALL_AFS_PATH_RENAME;
        uint32_t right = rename ? (AETHER_TASK_RIGHT_AFS_RENAME | AETHER_TASK_RIGHT_AFS_WRITE) :
                                  AETHER_TASK_RIGHT_AFS_DELETE;
        char source[AETHER_SYSCALL_MAX_AFS_PATH + 1u], dest[AETHER_SYSCALL_MAX_AFS_PATH + 1u];
        int64_t result = copy_user_afs_path(current, frame->rdi, frame->rsi, source);
        if (!result && rename) result = copy_user_afs_path(current, frame->rdx, frame->r10, dest);
        if (result) { frame->rax = (uint64_t)result; return frame; }
        if (!canonical_afs_path(source) || (rename && !canonical_afs_path(dest))) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL; return frame;
        }
        if (!task_has_path_right(current, source, right) ||
            (rename && !task_has_path_right(current, dest, right))) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES; return frame;
        }
        if (!user_interrupts_enabled) {
            frame->rax = (uint64_t)(int64_t)aether_afs_path_mutation(source, rename ? dest : 0);
            return frame;
        }
        result = aether_afs_path_mutation_begin(current->handle, source, rename ? dest : 0);
        if (result) { frame->rax = (uint64_t)result; return frame; }
        current->storage = (struct storage_operation){
            .active = true, .writing = true, .total = 0, .deadline = clock_ticks + 1000u
        };
        return storage_write_resume(current, frame);
    }
    case AETHER_SYSCALL_AFS_MKDIR: {
        if (current->storage.active && current->storage.writing)
            return storage_write_resume(current, frame);
        if (!(current->afs_rights & AETHER_TASK_RIGHT_AFS_WRITE)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            return frame;
        }
        char path[AETHER_SYSCALL_MAX_AFS_PATH + 1u];
        int64_t result = copy_user_afs_path(current, frame->rdi, frame->rsi, path);
        if (result) { frame->rax = (uint64_t)result; return frame; }
        if (!user_interrupts_enabled) {
            frame->rax = (uint64_t)(int64_t)aether_afs_path_mkdir(path);
            return frame;
        }
        result = aether_afs_mkdir_begin(current->handle, path);
        if (result) { frame->rax = (uint64_t)result; return frame; }
        current->storage = (struct storage_operation){
            .active = true, .writing = true, .total = 0, .deadline = clock_ticks + 1000u
        };
        return storage_write_resume(current, frame);
    }
    case AETHER_SYSCALL_AFS_DELETE: {
        if (current->storage.active && current->storage.writing)
            return storage_write_resume(current, frame);
        if (!task_has_any_afs_right(current, AETHER_TASK_RIGHT_AFS_DELETE)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            return frame;
        }
        char name[AETHER_SYSCALL_MAX_TASK_NAME + 1u];
        int64_t result = copy_user_filename(current, frame->rdi, frame->rsi, name);
        if (!result && !task_has_afs_right(current, name, AETHER_TASK_RIGHT_AFS_DELETE))
            result = -(int64_t)AETHER_SYSERR_EACCES;
        if (result) { frame->rax = (uint64_t)result; return frame; }
        if (!user_interrupts_enabled) {
            frame->rax = (uint64_t)(int64_t)aether_afs_file_delete(name);
            return frame;
        }
        result = aether_afs_delete_begin(current->handle, name);
        if (result) { frame->rax = (uint64_t)result; return frame; }
        current->storage = (struct storage_operation){
            .active = true, .writing = true, .total = 0, .deadline = clock_ticks + 1000u
        };
        return storage_write_resume(current, frame);
    }
    case AETHER_SYSCALL_AFS_RENAME: {
        if (current->storage.active && current->storage.writing)
            return storage_write_resume(current, frame);
        if (!task_has_any_afs_right(current, AETHER_TASK_RIGHT_AFS_WRITE |
                                            AETHER_TASK_RIGHT_AFS_RENAME)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            return frame;
        }
        char source[AETHER_SYSCALL_MAX_TASK_NAME + 1u];
        char destination[AETHER_SYSCALL_MAX_TASK_NAME + 1u];
        int64_t result = copy_user_filename(current, frame->rdi, frame->rsi, source);
        if (!result) result = copy_user_filename(current, frame->rdx, frame->r10, destination);
        if (result) { frame->rax = (uint64_t)result; return frame; }
        if (!task_can_rename_file(current, source) ||
            !task_can_rename_file(current, destination)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            return frame;
        }
        if (!user_interrupts_enabled) {
            frame->rax = (uint64_t)(int64_t)aether_afs_file_rename(source, destination);
            return frame;
        }
        result = aether_afs_rename_begin(current->handle, source, destination);
        if (result) { frame->rax = (uint64_t)result; return frame; }
        current->storage = (struct storage_operation){
            .active = true, .writing = true, .total = 0, .deadline = clock_ticks + 1000u
        };
        return storage_write_resume(current, frame);
    }
    case AETHER_SYSCALL_AFS_PATH_WRITE:
    case AETHER_SYSCALL_AFS_WRITE: {
        bool path_write = syscall_number == AETHER_SYSCALL_AFS_PATH_WRITE;
        if (current->storage.active && current->storage.writing)
            return storage_write_resume(current, frame);
        if (!path_write && !task_has_any_afs_right(current, AETHER_TASK_RIGHT_AFS_WRITE)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            return frame;
        }
        uint64_t name_length = frame->rsi;
        uint64_t size = frame->r10;
        if (size > AETHER_SYSCALL_MAX_AFS_IO) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
            return frame;
        }
        char name[AETHER_SYSCALL_MAX_AFS_PATH + 1u];
        int64_t name_result = path_write ?
            copy_user_afs_path(current, frame->rdi, name_length, name) :
            copy_user_filename(current, frame->rdi, name_length, name);
        if (name_result != 0) {
            frame->rax = (uint64_t)name_result;
            return frame;
        }
        if (path_write && !canonical_afs_path(name)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL; return frame;
        }
        if (!(path_write ? task_has_path_right(current, name, AETHER_TASK_RIGHT_AFS_WRITE) :
                           task_has_afs_right(current, name, AETHER_TASK_RIGHT_AFS_WRITE))) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            return frame;
        }
        if (!user_range(current, frame->rdx, size, false)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
            return frame;
        }
        if (user_interrupts_enabled) {
            if (path_write) {
                int result = aether_afs_path_write_begin(current->handle, name,
                    (const void *)(uintptr_t)frame->rdx, size);
                if (result) { frame->rax = (uint64_t)(int64_t)result; return frame; }
            } else if (!aether_afs_write_begin(current->handle, name,
                    (const void *)(uintptr_t)frame->rdx, size)) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
                return frame;
            }
            current->storage = (struct storage_operation){
                .active = true, .writing = true, .total = (uint32_t)size,
                .deadline = clock_ticks + 1000u
            };
            return storage_write_resume(current, frame);
        }
        if (path_write) {
            int result = aether_afs_path_write(name, (const void *)(uintptr_t)frame->rdx, size);
            frame->rax = result ? (uint64_t)(int64_t)result : size;
            return frame;
        }
        if (!aether_afs_is_mounted() || !aether_afs_file_write(name,
                (const void *)(uintptr_t)frame->rdx, size)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
            return frame;
        }
        frame->rax = size;
        return frame;
    }
    case AETHER_SYSCALL_TASK_REVOKE_RIGHTS: {
        uint64_t child_handle = frame->rdi;
        uint64_t requested = frame->rsi;
        int32_t child_slot = find_handle(child_handle);
        if (!requested || (requested & ~((uint64_t)AETHER_TASK_RIGHT_ALL)) != 0) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
            return frame;
        }
        if (child_handle == 0 || child_slot < 0 || child_slot == current_task ||
            find_child_slot(current, child_handle) < 0 ||
            tasks[child_slot].parent_handle != current->handle) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
            return frame;
        }
        for (uint32_t right = AETHER_TASK_RIGHT_AFS_READ;
             right <= AETHER_TASK_RIGHT_AFS_SPACE; right <<= 1u) {
            if ((requested & right) &&
                (!task_can_revoke_right(current, right) ||
                 !task_can_revoke_right(&tasks[child_slot], right))) {
                frame->rax = (uint64_t)-(int64_t)(task_can_revoke_right(current, right) ?
                    AETHER_SYSERR_EACCES : AETHER_SYSERR_EPERM);
                return frame;
            }
        }
        if ((requested & AETHER_TASK_RIGHT_NET) &&
            (!current->network_right || !tasks[child_slot].network_right)) {
            frame->rax = (uint64_t)-(int64_t)(current->network_right ?
                AETHER_SYSERR_EACCES : AETHER_SYSERR_EPERM);
            return frame;
        }
        if ((requested & AETHER_TASK_RIGHT_SYSTEM_TASKS) &&
            (!current->system_task_list_right ||
             !tasks[child_slot].system_task_list_right)) {
            frame->rax = (uint64_t)-(int64_t)(current->system_task_list_right ?
                AETHER_SYSERR_EACCES : AETHER_SYSERR_EPERM);
            return frame;
        }
        revoke_task_subtree_rights((uint32_t)child_slot, (uint32_t)requested);
        frame->rax = 0;
        return frame;
    }
    case AETHER_SYSCALL_TASK_CREATE_WITH_PATH_CAP: {
        char executable[AETHER_SYSCALL_MAX_TASK_NAME + 1u];
        char path[AETHER_SYSCALL_MAX_AFS_PATH + 1u];
        int64_t result = copy_user_filename(current, frame->rdi, frame->rsi, executable);
        if (result) { frame->rax = (uint64_t)result; return frame; }
        if (!task_has_afs_right(current, executable, AETHER_TASK_RIGHT_AFS_EXECUTE)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES; return frame;
        }
        uint64_t rights = frame->r8;
        uint32_t allowed = AETHER_TASK_RIGHT_AFS_READ | AETHER_TASK_RIGHT_AFS_WRITE |
                           AETHER_TASK_RIGHT_AFS_RENAME | AETHER_TASK_RIGHT_AFS_DELETE;
        if (!rights || (rights & ~(uint64_t)allowed)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL; return frame;
        }
        result = copy_user_afs_path(current, frame->rdx, frame->r10, path);
        const char *canonical = result ? 0 : canonical_afs_path(path);
        if (result || !canonical) {
            frame->rax = result ? (uint64_t)result : (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
            return frame;
        }
        for (uint32_t right = 1; right <= AETHER_TASK_RIGHT_AFS_DELETE; right <<= 1u)
            if ((rights & right) && !task_has_path_right(current, canonical, right)) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EPERM; return frame;
            }
        int32_t slot = find_free_child_slot(current);
        if (slot < 0) { frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN; return frame; }
        uint64_t handle = 0;
        result = load_aex_task(executable, current->handle, 0, false, false,
                               0, 0, 0, &handle);
        if (result) { frame->rax = (uint64_t)result; return frame; }
        int32_t child = find_handle(handle);
        if (child < 0) { frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO; return frame; }
        tasks[child].afs_path_rights = (uint32_t)rights;
        uint32_t i = 0;
        do { tasks[child].afs_path[i] = canonical[i]; } while (canonical[i++]);
        current->child_handles[slot] = handle;
        frame->rax = handle;
        return frame;
    }
    case AETHER_SYSCALL_TASK_CREATE:
    case AETHER_SYSCALL_TASK_CREATE_CAPTURE:
    case AETHER_SYSCALL_TASK_CREATE_STREAM:
    case AETHER_SYSCALL_TASK_CREATE_WITH_RIGHTS:
    case AETHER_SYSCALL_TASK_CREATE_WITH_CAPS:
    case AETHER_SYSCALL_TASK_CREATE_WITH_CAPS_AND_ARGS:
    case AETHER_SYSCALL_TASK_CREATE_WITH_ARGS: {
        bool scoped = syscall_number == AETHER_SYSCALL_TASK_CREATE_WITH_CAPS ||
                      syscall_number == AETHER_SYSCALL_TASK_CREATE_WITH_CAPS_AND_ARGS ||
                      syscall_number == AETHER_SYSCALL_TASK_CREATE_WITH_ARGS;
        if (!scoped &&
            (current->afs_rights & AETHER_TASK_RIGHT_AFS_EXECUTE) == 0) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            return frame;
        }
        uint64_t length = frame->rsi;
        char name[AETHER_SYSCALL_MAX_TASK_NAME + 1u];
        int64_t name_result = copy_user_filename(current, frame->rdi,
                                                  length, name);
        if (name_result != 0) {
            frame->rax = (uint64_t)name_result;
            return frame;
        }
        uint32_t child_afs_rights = 0;
        bool child_network_right = false;
        bool child_system_control_right = false;
        bool child_system_task_list_right = false;
        struct aether_task_file_cap child_file_caps[TASK_FILE_CAPS_MAX];
        uint32_t child_file_cap_count = 0;
        if (syscall_number == AETHER_SYSCALL_TASK_CREATE_WITH_RIGHTS ||
            syscall_number == AETHER_SYSCALL_TASK_CREATE_CAPTURE ||
            syscall_number == AETHER_SYSCALL_TASK_CREATE_STREAM) {
            if ((frame->rdx & ~((uint64_t)AETHER_TASK_RIGHT_ALL)) != 0) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
                return frame;
            }
            child_afs_rights = (uint32_t)frame->rdx & AETHER_TASK_RIGHT_AFS_ALL;
            child_network_right = (frame->rdx & AETHER_TASK_RIGHT_NET) != 0;
            child_system_control_right =
                (frame->rdx & AETHER_TASK_RIGHT_SYSTEM_CONTROL) != 0;
            child_system_task_list_right =
                (frame->rdx & AETHER_TASK_RIGHT_SYSTEM_TASKS) != 0;
            if ((child_afs_rights & ~current->afs_rights) != 0 ||
                (child_network_right && !current->network_right) ||
                (child_system_control_right && !current->system_control_right) ||
                (child_system_task_list_right && !current->system_task_list_right)) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EPERM;
                return frame;
            }
        } else if (scoped) {
            if ((frame->rdx & ~((uint64_t)AETHER_TASK_RIGHT_ALL)) != 0) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
                return frame;
            }
            child_afs_rights = (uint32_t)frame->rdx & AETHER_TASK_RIGHT_AFS_ALL;
            child_network_right = (frame->rdx & AETHER_TASK_RIGHT_NET) != 0;
            child_system_task_list_right =
                (frame->rdx & AETHER_TASK_RIGHT_SYSTEM_TASKS) != 0;
            if ((child_afs_rights & ~current->afs_rights) != 0 ||
                (child_network_right && !current->network_right) ||
                (child_system_task_list_right && !current->system_task_list_right)) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EPERM;
                return frame;
            }
            int64_t caps_result = copy_user_file_caps(current, frame->r10,
                    frame->r8, child_file_caps);
            if (caps_result != 0) {
                frame->rax = (uint64_t)caps_result;
                return frame;
            }
            child_file_cap_count = (uint32_t)frame->r8;
        }
        if (scoped) {
            if (!task_has_afs_right(current, name,
                                    AETHER_TASK_RIGHT_AFS_EXECUTE)) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
                return frame;
            }
        }
        struct aether_task_args args;
        bool has_args = syscall_number == AETHER_SYSCALL_TASK_CREATE_WITH_ARGS ||
                        syscall_number == AETHER_SYSCALL_TASK_CREATE_WITH_CAPS_AND_ARGS ||
                        ((syscall_number == AETHER_SYSCALL_TASK_CREATE_CAPTURE ||
                          syscall_number == AETHER_SYSCALL_TASK_CREATE_STREAM) && frame->r10 != 0);
        if (has_args) {
            int64_t args_result = copy_user_task_args(current,
                (syscall_number == AETHER_SYSCALL_TASK_CREATE_CAPTURE ||
                 syscall_number == AETHER_SYSCALL_TASK_CREATE_STREAM) ? frame->r10 : frame->r9, &args);
            if (args_result != 0) {
                frame->rax = (uint64_t)args_result;
                return frame;
            }
        }
        int32_t child_slot = find_free_child_slot(current);
        if (child_slot < 0) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN;
            return frame;
        }
        uint64_t handle = 0;
        int64_t result = load_aex_task(name, current->handle,
                                       child_afs_rights, child_network_right,
                                       child_system_control_right,
                                       child_file_caps,
                                       child_file_cap_count,
                                       has_args ? &args : 0, &handle);
        if (result == 0) {
            int32_t child = find_handle(handle);
            if (child >= 0) tasks[child].system_task_list_right = child_system_task_list_right;
            if (syscall_number == AETHER_SYSCALL_TASK_CREATE_CAPTURE ||
                syscall_number == AETHER_SYSCALL_TASK_CREATE_STREAM) {
                if (child >= 0) {
                    tasks[child].capture_output = true;
                    tasks[child].stream_output = syscall_number == AETHER_SYSCALL_TASK_CREATE_STREAM;
                }
            }
            current->child_handles[child_slot] = handle;
            frame->rax = handle;
        } else {
            frame->rax = (uint64_t)result;
        }
        return frame;
    }
    /* Byte-oriented input for stream clients. CONSOLE_READ remains line oriented. */
    case AETHER_SYSCALL_TASK_STREAM_READ: {
        uint64_t capacity = frame->rsi;
        if (!current->capture_output) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
        } else if (!capacity || capacity > AETHER_SYSCALL_MAX_WRITE) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
        } else if (!user_range(current, frame->rdi, capacity, true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        } else if (!current->input.count && !current->input.closed) {
            return stream_block(current, frame, TASK_BLOCK_CONSOLE);
        } else {
            uint8_t *destination = (uint8_t *)(uintptr_t)frame->rdi;
            uint32_t count = 0;
            while (count < capacity && aether_task_input_read(&current->input, &destination[count]))
                ++count;
            frame->rax = count;
        }
        return frame;
    }
    /* A captured child reads from its private input stream. A zero-length
       write closes the stream after the queued bytes have been consumed. */
    case AETHER_SYSCALL_TASK_INPUT_WRITE: {
        int32_t child = find_handle(frame->rdi);
        uint64_t length = frame->rdx;
        if (find_child_slot(current, frame->rdi) < 0 || child < 0 ||
            tasks[child].parent_handle != current->handle ||
            !tasks[child].capture_output || tasks[child].state == TASK_ZOMBIE) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
        } else if (length > AETHER_SYSCALL_MAX_WRITE) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
        } else if (length && !user_range(current, frame->rsi, length, false)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        } else {
            struct task_control *target = &tasks[child];
            const volatile uint8_t *source = (const volatile uint8_t *)(uintptr_t)frame->rsi;
            int64_t result = aether_task_input_write(&target->input, source, (uint32_t)length);
            frame->rax = (uint64_t)result;
            if (result >= 0 && target->state == TASK_BLOCKED &&
                target->block_reason == TASK_BLOCK_CONSOLE) {
                target->block_reason = TASK_BLOCK_NONE;
                target->state = TASK_READY;
            }
        }
        return frame;
    }
    /* Only the creating parent may drain a captured child's console output.
       Drain before TASK_WAIT, which releases the child slot. */
    case AETHER_SYSCALL_TASK_CAPTURE_READ: {
        int32_t child = find_handle(frame->rdi);
        uint64_t capacity = frame->rdx;
        if (find_child_slot(current, frame->rdi) < 0 || child < 0 ||
            tasks[child].parent_handle != current->handle || !tasks[child].capture_output) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
        } else if (capacity == 0 || capacity > AETHER_SYSCALL_MAX_WRITE) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
        } else if (!user_range(current, frame->rsi, capacity, true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
        } else {
            struct task_control *source = &tasks[child];
            uint8_t *target = (uint8_t *)(uintptr_t)frame->rsi;
            uint32_t count = 0;
            while (count < capacity && source->capture_count) {
                target[count++] = source->capture_bytes[source->capture_head];
                source->capture_head = (source->capture_head + 1u) % AETHER_TASK_CAPTURE_CAPACITY;
                --source->capture_count;
            }
            if (count && source->state == TASK_BLOCKED && source->block_reason == TASK_BLOCK_OUTPUT) {
                source->block_reason = TASK_BLOCK_NONE;
                source->state = TASK_READY;
            }
            if (!count && source->capture_overflow) {
                source->capture_overflow = false;
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
            } else frame->rax = count;
        }
        return frame;
    }
    case AETHER_SYSCALL_TASK_WAIT: {
        uint64_t handle = frame->rdi;
        bool has_children = false;
        for (uint32_t i = 0; i < TASK_CHILD_COUNT_MAX; ++i)
            has_children = has_children || current->child_handles[i] != 0;
        if (!has_children) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_ECHILD;
            return frame;
        }
        int32_t child_slot = find_child_slot(current, handle);
        int32_t child = find_handle(handle);
        if (child_slot < 0 || child < 0 ||
            tasks[child].parent_handle != current->handle) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
            return frame;
        }
        if (tasks[child].state == TASK_ZOMBIE) {
            uint64_t exit_value = tasks[child].exit_value;
            current->child_handles[child_slot] = 0;
            tasks[child].parent_handle = 0;
            tasks[child].state = TASK_DEAD;
            if (!cleanup_task(&tasks[child])) {
                cleanup_succeeded = false;
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
            } else {
                frame->rax = exit_value;
            }
            return frame;
        }
        current->state = TASK_BLOCKED;
        current->block_reason = TASK_BLOCK_CHILD;
        current->waiting_child_handle = handle;
        int32_t next = select_next();
        if (next < 0) {
            if (task_blocks_remain()) return switch_to(-1);
            current->state = TASK_RUNNING;
            current->block_reason = TASK_BLOCK_NONE;
            current->waiting_child_handle = 0;
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN;
            return frame;
        }
        return switch_to(next);
    }
    case AETHER_SYSCALL_TASK_STATUS: {
        int32_t child = find_handle(frame->rdi);
        if (find_child_slot(current, frame->rdi) < 0 || child < 0 ||
            tasks[child].parent_handle != current->handle) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
            frame->rdx = 0;
            return frame;
        }
        frame->rdx = 0;
        switch (tasks[child].state) {
        case TASK_READY:
            frame->rax = AETHER_TASK_STATUS_READY;
            break;
        case TASK_RUNNING:
            frame->rax = AETHER_TASK_STATUS_RUNNING;
            break;
        case TASK_BLOCKED:
            frame->rax = AETHER_TASK_STATUS_BLOCKED;
            break;
        case TASK_ZOMBIE:
            frame->rax = AETHER_TASK_STATUS_EXITED;
            frame->rdx = tasks[child].exit_value;
            break;
        default:
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
            break;
        }
        return frame;
    }
    case AETHER_SYSCALL_TASK_CHILDREN: {
        uint64_t capacity = frame->rsi;
        if (capacity > TASK_CHILD_COUNT_MAX) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
            frame->rdx = 0;
            return frame;
        }
        uint32_t count = 0;
        for (uint32_t i = 0; i < TASK_CHILD_COUNT_MAX; ++i)
            if (current->child_handles[i] != 0) ++count;
        if (capacity < count) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
            frame->rdx = count;
            return frame;
        }
        uint64_t bytes = (uint64_t)count * sizeof(struct aether_task_child_info);
        if (bytes && !user_range(current, frame->rdi, bytes, true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
            frame->rdx = 0;
            return frame;
        }
        struct aether_task_child_info *entries =
            (struct aether_task_child_info *)(uintptr_t)frame->rdi;
        uint32_t written = 0;
        for (uint32_t i = 0; i < TASK_CHILD_COUNT_MAX; ++i) {
            uint64_t handle = current->child_handles[i];
            if (!handle) continue;
            int32_t child = find_handle(handle);
            if (child < 0 || tasks[child].parent_handle != current->handle) {
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
                frame->rdx = 0;
                return frame;
            }
            struct aether_task_child_info entry = {
                .handle = handle,
                .state = AETHER_TASK_STATUS_READY,
                .reserved = 0,
                .exit_status = 0,
            };
            switch (tasks[child].state) {
            case TASK_READY: entry.state = AETHER_TASK_STATUS_READY; break;
            case TASK_RUNNING: entry.state = AETHER_TASK_STATUS_RUNNING; break;
            case TASK_BLOCKED: entry.state = AETHER_TASK_STATUS_BLOCKED; break;
            case TASK_ZOMBIE:
                entry.state = AETHER_TASK_STATUS_EXITED;
                entry.exit_status = (int64_t)tasks[child].exit_value;
                break;
            default:
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
                frame->rdx = 0;
                return frame;
            }
            entries[written++] = entry;
        }
        frame->rax = written;
        frame->rdx = 0;
        return frame;
    }
    case AETHER_SYSCALL_TASK_SYSTEM_LIST: {
        if (!current->system_task_list_right) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            frame->rdx = 0;
            return frame;
        }
        uint64_t capacity = frame->rsi;
        if (capacity > AETHER_TASK_SYSTEM_MAX) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
            frame->rdx = 0;
            return frame;
        }
        uint32_t count = 0;
        for (uint32_t i = 2; i < TASK_COUNT; ++i)
            if (tasks[i].executable && tasks[i].state != TASK_UNUSED &&
                tasks[i].state != TASK_DEAD) ++count;
        if (capacity < count) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
            frame->rdx = count;
            return frame;
        }
        uint64_t bytes = (uint64_t)count * sizeof(struct aether_task_system_info);
        if (bytes && !user_range(current, frame->rdi, bytes, true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
            frame->rdx = 0;
            return frame;
        }
        struct aether_task_system_info *entries =
            (struct aether_task_system_info *)(uintptr_t)frame->rdi;
        uint32_t written = 0;
        for (uint32_t i = 2; i < TASK_COUNT; ++i) {
            const struct task_control *task = &tasks[i];
            if (!task->executable || task->state == TASK_UNUSED ||
                task->state == TASK_DEAD) continue;
            struct aether_task_system_info entry = {
                .handle = task->handle,
                .parent_handle = task->parent_handle,
                .state = AETHER_TASK_STATUS_READY,
                .name_length = task->executable_name_length,
                .exit_status = 0,
            };
            switch (task->state) {
            case TASK_READY: entry.state = AETHER_TASK_STATUS_READY; break;
            case TASK_RUNNING: entry.state = AETHER_TASK_STATUS_RUNNING; break;
            case TASK_BLOCKED: entry.state = AETHER_TASK_STATUS_BLOCKED; break;
            case TASK_ZOMBIE:
                entry.state = AETHER_TASK_STATUS_EXITED;
                entry.exit_status = (int64_t)task->exit_value;
                break;
            default:
                frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
                frame->rdx = 0;
                return frame;
            }
            for (uint32_t j = 0; j < task->executable_name_length; ++j)
                entry.name[j] = task->executable_name[j];
            entries[written++] = entry;
        }
        frame->rax = written;
        frame->rdx = 0;
        return frame;
    }
    case AETHER_SYSCALL_MEMORY_INFO: {
        if (!current->system_task_list_right) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            frame->rdx = 0;
            return frame;
        }
        if (!user_range(current, frame->rdi, sizeof(struct aether_memory_info), true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
            frame->rdx = 0;
            return frame;
        }
        struct aether_memory_stats stats;
        if (!aether_memory_snapshot(&stats)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
            frame->rdx = 0;
            return frame;
        }
        struct aether_memory_info info = {
            .managed_pages = stats.managed_pages,
            .free_pages = stats.free_pages,
            .free_pages_above_1g = stats.free_pages_above_1g,
            .normalized_regions = stats.normalized_regions,
        };
        *(struct aether_memory_info *)(uintptr_t)frame->rdi = info;
        frame->rax = 0;
        frame->rdx = 0;
        return frame;
    }
    case AETHER_SYSCALL_TASK_TERMINATE: {
        uint64_t handle = frame->rdi;
        int32_t child_slot = find_child_slot(current, handle);
        int32_t child = find_handle(handle);
        if (child_slot < 0 || child < 0 ||
            tasks[child].parent_handle != current->handle) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
            return frame;
        }
        if (tasks[child].state == TASK_ZOMBIE) {
            frame->rax = 1; /* It had already exited; its exit value is unchanged. */
            return frame;
        }
        if (tasks[child].state == TASK_RUNNING) {
            /* Its stack and address space belong to another CPU until it
               enters the kernel. Retire it at the next interrupt or syscall. */
            tasks[child].terminate_requested = true;
            ++remote_terminations;
            frame->rax = 0;
            return frame;
        }
        if (tasks[child].state != TASK_READY &&
            tasks[child].state != TASK_BLOCKED) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBUSY;
            return frame;
        }
        task_record_exit(&tasks[child], AETHER_TASK_EXIT_TERMINATED);
        frame->rax = 0;
        return frame;
    }
    case AETHER_SYSCALL_SURFACE_CREATE: {
        uint64_t width = frame->rdi;
        uint64_t height = frame->rsi;
        if (current->graphics_pixels) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBUSY;
            return frame;
        }
        if (!aether_framebuffer_ready()) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_ENODEV;
            return frame;
        }
        if (width == 0 || height == 0) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
            return frame;
        }
        if (width > AETHER_SURFACE_MAX_WIDTH ||
            height > AETHER_SURFACE_MAX_HEIGHT) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
            return frame;
        }
        if (next_graphics_handle == UINT64_MAX) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN;
            return frame;
        }
        uint64_t pixels = width * height;
        uint32_t *buffer = aether_heap_calloc(pixels, sizeof(uint32_t));
        if (!buffer) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_ENOMEM;
            return frame;
        }
        current->graphics_handle = ++next_graphics_handle;
        current->graphics_pixels = buffer;
        current->graphics_width = (uint32_t)width;
        current->graphics_height = (uint32_t)height;
        frame->rax = current->graphics_handle;
        return frame;
    }
    case AETHER_SYSCALL_SURFACE_FULLSCREEN: {
        if (!current->graphics_pixels || frame->rdi != current->graphics_handle) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
            return frame;
        }
        if (frame->rsi > 1u || (frame->rsi &&
            (current->graphics_width != 640u || current->graphics_height != 400u ||
             (current->graphics_visible && (current->graphics_x || current->graphics_y))))) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
            return frame;
        }
        bool previous = current->graphics_fullscreen;
        current->graphics_fullscreen = frame->rsi != 0;
        if (current->graphics_fullscreen) {
            current->graphics_dirty = true;
            current->graphics_left = current->graphics_top = 0;
            current->graphics_right = 640; current->graphics_bottom = 400;
        }
        if (current->graphics_visible && !render_graphics_surfaces()) {
            current->graphics_fullscreen = previous;
            (void)render_graphics_surfaces();
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
            return frame;
        }
        frame->rax = 0;
        return frame;
    }
    case AETHER_SYSCALL_SURFACE_UPDATE: {
        uint64_t handle = frame->rdi;
        uint64_t offset = frame->rsi;
        uint64_t length = frame->r10;
        if (!current->graphics_pixels || handle != current->graphics_handle) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
            return frame;
        }
        if (length > AETHER_SYSCALL_MAX_SURFACE_UPDATE) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_E2BIG;
            return frame;
        }
        uint64_t total = (uint64_t)current->graphics_width *
                         current->graphics_height * sizeof(uint32_t);
        if ((offset & 3u) != 0 || (length & 3u) != 0 || offset > total ||
            length > total - offset) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
            return frame;
        }
        if (!user_range(current, frame->rdx, length, false)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
            return frame;
        }
        const volatile uint8_t *source =
            (const volatile uint8_t *)(uintptr_t)frame->rdx;
        uint8_t *destination = (uint8_t *)current->graphics_pixels + offset;
        for (uint64_t i = 0; i < length; ++i) destination[i] = source[i];
        if (current->graphics_fullscreen && length) {
            uint32_t first = (uint32_t)(offset / 4u);
            uint32_t last = (uint32_t)((offset + length) / 4u - 1u);
            uint32_t top = first / 640u, bottom = last / 640u + 1u;
            uint32_t left = first / 640u == last / 640u ? first % 640u : 0;
            uint32_t right = first / 640u == last / 640u ? last % 640u + 1u : 640u;
            if (!current->graphics_dirty) {
                current->graphics_left = left; current->graphics_right = right;
                current->graphics_top = top; current->graphics_bottom = bottom;
                current->graphics_dirty = true;
            } else {
                if (left < current->graphics_left) current->graphics_left = left;
                if (right > current->graphics_right) current->graphics_right = right;
                if (top < current->graphics_top) current->graphics_top = top;
                if (bottom > current->graphics_bottom) current->graphics_bottom = bottom;
            }
        }
        frame->rax = length;
        return frame;
    }
    case AETHER_SYSCALL_SURFACE_PRESENT: {
        uint64_t handle = frame->rdi;
        int64_t signed_x = (int64_t)frame->rsi;
        int64_t signed_y = (int64_t)frame->rdx;
        int32_t x = (int32_t)signed_x;
        int32_t y = (int32_t)signed_y;
        if (!current->graphics_pixels || handle != current->graphics_handle) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
            return frame;
        }
        if (signed_x != x || signed_y != y ||
            (current->graphics_fullscreen && (x != 0 || y != 0))) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EINVAL;
            return frame;
        }
        if (next_graphics_order == UINT64_MAX) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN;
            return frame;
        }
        int32_t old_x = current->graphics_x;
        int32_t old_y = current->graphics_y;
        uint64_t old_order = current->graphics_order;
        bool old_visible = current->graphics_visible;
        current->graphics_x = x;
        current->graphics_y = y;
        current->graphics_order = ++next_graphics_order;
        current->graphics_visible = true;
        bool alone = current->graphics_fullscreen;
        if (alone) {
            for (uint32_t i = 0; i < TASK_COUNT; ++i)
                if (i != (uint32_t)current_task && tasks[i].graphics_pixels &&
                    tasks[i].graphics_visible) alone = false;
        }
        bool rendered;
        if (alone) {
            uint32_t left = old_visible ? current->graphics_left : 0;
            uint32_t top = old_visible ? current->graphics_top : 0;
            uint32_t right = old_visible ? current->graphics_right : 640;
            uint32_t bottom = old_visible ? current->graphics_bottom : 400;
            rendered = (!current->graphics_dirty && old_visible) ||
                aether_framebuffer_present_desktop(current->graphics_pixels, left, top, right, bottom);
        } else rendered = render_graphics_surfaces();
        if (!rendered) {
            current->graphics_x = old_x;
            current->graphics_y = old_y;
            current->graphics_order = old_order;
            current->graphics_visible = old_visible;
            (void)render_graphics_surfaces();
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
            return frame;
        }
        current->graphics_dirty = false;
        frame->rax = 0;
        return frame;
    }
    case AETHER_SYSCALL_SURFACE_DESTROY: {
        if (!current->graphics_pixels ||
            frame->rdi != current->graphics_handle) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EBADF;
            return frame;
        }
        frame->rax = release_graphics_surface(current) ? 0 :
            (uint64_t)-(int64_t)AETHER_SYSERR_EIO;
        return frame;
    }
    case AETHER_SYSCALL_INPUT_KEY_READ: {
        if (graphics_foreground_task() != current_task) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
        } else {
            uint8_t value = 0;
            frame->rax = aether_keyboard_try_read_byte(current->handle, &value) ? value :
                (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN;
        }
        return frame;
    }
    case AETHER_SYSCALL_INPUT_MOUSE_READ: {
        if (graphics_foreground_task() != current_task) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EACCES;
            return frame;
        }
        if (!user_range(current, frame->rdi, sizeof(struct aether_mouse_event), true)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EFAULT;
            return frame;
        }
        struct aether_mouse_event event;
        if (!aether_mouse_try_read_event(current->handle, &event)) {
            frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_EAGAIN;
            return frame;
        }
        volatile uint8_t *destination = (volatile uint8_t *)(uintptr_t)frame->rdi;
        const uint8_t *source = (const uint8_t *)&event;
        for (size_t i = 0; i < sizeof(event); ++i) destination[i] = source[i];
        frame->rax = 1;
        return frame;
    }
    default:
        frame->rax = (uint64_t)-(int64_t)AETHER_SYSERR_ENOSYS;
        return frame;
    }
}

bool aether_task_active(void) { return prepared; }
bool aether_task_test_passed(void) { return passed; }
bool aether_task_session_finished(void) {
    return !prepared && aex_loaded_count != 0 && cleanup_succeeded &&
        aex_completed_count == aex_loaded_count;
}
uint64_t aether_task_ipc_block_count(void) { return ipc_block_count; }
uint64_t aether_task_ipc_wake_count(void) { return ipc_wake_count; }
bool aether_task_executable_passed(void) {
    return aether_task_session_finished() && aex_spawn_count == 3u && aex_exits_valid;
}
uint64_t aether_task_executable_diagnostic(void) {
    return (uint64_t)aex_loaded_count | ((uint64_t)aex_spawn_count << 8) |
        ((uint64_t)(cleanup_succeeded ? 1u : 0u) << 16) |
        ((uint64_t)aex_completed_count << 24) |
        ((uint64_t)(aex_exits_valid ? 1u : 0u) << 40);
}
uint64_t aether_task_first_bad_exit(void) { return aex_first_bad_exit; }
const struct aether_vm_space *aether_task_address_space(void) {
    return current_task < 0 ? 0 : &tasks[current_task].memory->space;
}
uintptr_t aether_task_kernel_stack_top(void) {
    return current_task < 0 ? 0 :
        (uintptr_t)(tasks[current_task].kernel_stack + TASK_KERNEL_STACK_SIZE);
}
uint64_t aether_task_first_entry(void) {
    return current_task < 0 ? 0 : tasks[current_task].entry;
}
uint64_t aether_task_first_user_stack(void) {
    return current_task < 0 ? 0 : tasks[current_task].user_stack;
}
