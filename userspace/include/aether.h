#ifndef AETHER_USERSPACE_AETHER_H
#define AETHER_USERSPACE_AETHER_H

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#define AETHER_SYS_ABI_VERSION 0u
#define AETHER_SYS_CONSOLE_WRITE 1u
#define AETHER_SYS_YIELD 2u
#define AETHER_SYS_IPC_SEND 3u
#define AETHER_SYS_IPC_RECEIVE_BLOCKING 22u
#define AETHER_SYS_IPC_RECEIVE_FROM 23u
#define AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM 24u
#define AETHER_SYS_TASK_EXIT 5u
#define AETHER_SYS_TASK_WAIT 11u
#define AETHER_SYS_TASK_STATUS 12u
#define AETHER_TASK_STATUS_READY 1u
#define AETHER_TASK_STATUS_RUNNING 2u
#define AETHER_TASK_STATUS_BLOCKED 3u
#define AETHER_TASK_STATUS_EXITED 4u
#define AETHER_TASK_CHILDREN_MAX 4u
#define AETHER_TASK_SYSTEM_MAX 10u

struct aether_task_child_info {
    uint64_t handle;
    uint32_t state;
    uint32_t reserved;
    int64_t exit_status;
};
_Static_assert(sizeof(struct aether_task_child_info) == 24u,
               "task child information ABI size");
struct aether_task_system_info {
    uint64_t handle;
    uint64_t parent_handle;
    uint32_t state;
    uint32_t name_length;
    int64_t exit_status;
    char name[56];
};
_Static_assert(sizeof(struct aether_task_system_info) == 88u,
               "system task information ABI size");
struct aether_afs_space_info {
    uint64_t total_blocks;
    uint64_t free_blocks;
    uint32_t block_size;
    uint32_t reserved;
};
_Static_assert(sizeof(struct aether_afs_space_info) == 24u,
               "AFS space information ABI size");
#define AETHER_SYS_TASK_CREATE_WITH_RIGHTS 13u
#define AETHER_SYS_TASK_CREATE_WITH_CAPS 14u
#define AETHER_SYS_TASK_TERMINATE 15u
#define AETHER_SYS_SURFACE_CREATE 16u
#define AETHER_SYS_SURFACE_UPDATE 17u
#define AETHER_SYS_SURFACE_PRESENT 18u
#define AETHER_SYS_SURFACE_DESTROY 19u
#define AETHER_SYS_INPUT_KEY_READ 20u
#define AETHER_SYS_INPUT_MOUSE_READ 21u
#define AETHER_SYS_CONSOLE_READ 9u
#define AETHER_SYS_AFS_READ 7u
#define AETHER_SYS_AFS_WRITE 8u
#define AETHER_SYS_AFS_LIST 10u
#define AETHER_SYS_IPC_GRANT 25u
#define AETHER_SYS_IPC_PEER_ALIVE 26u
#define AETHER_SYS_NET_FRAME_SEND 27u
#define AETHER_SYS_NET_FRAME_RECEIVE 28u
#define AETHER_SYS_NET_GET_MAC 29u
#define AETHER_SYS_CLOCK_TICKS 30u
#define AETHER_SYS_RANDOM 31u
#define AETHER_SYS_CONSOLE_READ_INTERRUPTIBLE 32u
#define AETHER_SYS_TASK_CREATE_WITH_ARGS 33u
#define AETHER_SYS_WAIT_EVENT 34u
#define AETHER_SYS_IPC_REVOKE 35u
#define AETHER_SYS_IPC_SEND_BLOCKING 36u
#define AETHER_SYS_THREAD_CREATE 37u
#define AETHER_SYS_MEMORY_MAP 38u
#define AETHER_SYS_MEMORY_UNMAP 39u
#define AETHER_SYS_FUTEX_WAIT 40u
#define AETHER_SYS_FUTEX_WAKE 41u
#define AETHER_MEMORY_MAX_PAGES 256u
#define AETHER_MEMORY_MAX_MAPPINGS 16u
#define AETHER_SYS_TLS_SET 42u
#define AETHER_SYS_TLS_GET 43u
#define AETHER_SYS_CLOCK_UTC 44u
#define AETHER_SYS_NET_WAIT 45u
#define AETHER_SYS_AFS_RENAME 46u
#define AETHER_SYS_AFS_DELETE 47u
#define AETHER_SYS_AFS_PATH_READ 48u
#define AETHER_SYS_AFS_PATH_LIST 49u
#define AETHER_SYS_AFS_MKDIR 50u
#define AETHER_SYS_AFS_PATH_WRITE 51u
#define AETHER_SYS_AFS_PATH_RENAME 52u
#define AETHER_SYS_AFS_PATH_DELETE 53u
#define AETHER_SYS_TASK_CREATE_WITH_PATH_CAP 54u
#define AETHER_SYS_SURFACE_FULLSCREEN 55u
#define AETHER_SYS_TASK_CREATE_CAPTURE 56u
#define AETHER_SYS_TASK_CAPTURE_READ 57u
#define AETHER_SYS_TASK_INPUT_WRITE 58u
#define AETHER_SYS_TASK_CREATE_STREAM 59u
#define AETHER_SYS_TASK_CREATE_WITH_CAPS_AND_ARGS 62u
#define AETHER_SYS_TASK_STREAM_READ 60u
#define AETHER_SYS_TASK_REVOKE_RIGHTS 61u
#define AETHER_SYS_TASK_CHILDREN 63u
#define AETHER_SYS_AFS_SPACE 64u
#define AETHER_SYS_REBOOT 65u
#define AETHER_SYS_POWEROFF 66u
#define AETHER_SYS_TASK_SYSTEM_LIST 67u
#define AETHER_SYS_MEMORY_INFO 68u
#define AETHER_AFS_PATH_MAX 912u
#define AETHER_PAGE_SIZE 4096u
#define AETHER_IPC_QUEUE_CAPACITY 8u
#define AETHER_TASK_ARGS_MAX 8u
#define AETHER_TASK_ARG_SIZE 64u
#define AETHER_TASK_FILE_CAP_NAME_MAX 56u
#define AETHER_TASK_FILE_CAPS_MAX 8u
#define AETHER_TASK_RIGHT_AFS_READ 1u
#define AETHER_TASK_RIGHT_AFS_WRITE 2u
#define AETHER_TASK_RIGHT_AFS_EXECUTE 4u
#define AETHER_TASK_RIGHT_NET 8u
#define AETHER_TASK_RIGHT_AFS_RENAME 16u
#define AETHER_TASK_RIGHT_AFS_DELETE 32u
#define AETHER_TASK_RIGHT_AFS_SPACE 64u
#define AETHER_TASK_RIGHT_SYSTEM_CONTROL 128u
#define AETHER_TASK_RIGHT_SYSTEM_TASKS 256u
struct aether_task_args {
    uint32_t count, reserved;
    char values[AETHER_TASK_ARGS_MAX][AETHER_TASK_ARG_SIZE];
};
struct aether_task_file_cap {
    char name[AETHER_TASK_FILE_CAP_NAME_MAX];
    uint32_t name_length, rights;
};
struct aether_memory_info {
    uint32_t managed_pages;
    uint32_t free_pages;
    uint32_t free_pages_above_1g;
    uint32_t normalized_regions;
};
_Static_assert(sizeof(struct aether_task_args) == 520u, "AEX argument ABI size");
_Static_assert(sizeof(struct aether_task_file_cap) == 64u, "AEX capability ABI size");
_Static_assert(sizeof(struct aether_memory_info) == 16u, "memory information ABI size");
#define AETHER_RANDOM_MAX 64u
#define AETHER_CLOCK_HZ 100u
#define AETHER_SYS_TASK_RIGHT_NET 0x08u
#define AETHER_NET_MAX_FRAME 1514u

#define AETHER_EAGAIN 11
#define AETHER_EIO 5
#define AETHER_ENODEV 19
#define AETHER_EBUSY 16
#define AETHER_EINVAL 22
#define AETHER_EACCES 13
#define AETHER_EBADF 9
#define AETHER_EFAULT 14
#define AETHER_E2BIG 7
#define AETHER_EPERM 1
#define AETHER_ENOENT 2
#define AETHER_EEXIST 17
#define AETHER_EPIPE 32

struct aether_mouse_event {
    int16_t delta_x;
    int16_t delta_y;
    uint8_t buttons;
    int8_t wheel_delta; /* Positive is wheel-up; zero for non-wheel devices. */
    uint8_t reserved[2];
};
_Static_assert(sizeof(struct aether_mouse_event) == 8u, "mouse input ABI size");

static inline int64_t aether_syscall6(uint64_t number, uint64_t arg1,
                                      uint64_t arg2, uint64_t arg3,
                                      uint64_t arg4, uint64_t arg5,
                                      uint64_t arg6) {
    register uint64_t r10 __asm__("r10") = arg4;
    register uint64_t r8 __asm__("r8") = arg5;
    register uint64_t r9 __asm__("r9") = arg6;
    int64_t result = (int64_t)number;
    __asm__ volatile("int $0x80"
        : "+a"(result)
        : "D"(arg1), "S"(arg2), "d"(arg3), "r"(r10), "r"(r8), "r"(r9)
        : "rcx", "r11", "memory");
    return result;
}

static inline int64_t aether_call0(uint64_t number) {
    return aether_syscall6(number, 0, 0, 0, 0, 0, 0);
}
static inline int64_t aether_call1(uint64_t number, uint64_t arg1) {
    return aether_syscall6(number, arg1, 0, 0, 0, 0, 0);
}
static inline int64_t aether_call2(uint64_t number, uint64_t arg1, uint64_t arg2) {
    return aether_syscall6(number, arg1, arg2, 0, 0, 0, 0);
}
static inline int64_t aether_task_revoke_rights(uint64_t child, uint32_t rights) {
    return aether_call2(AETHER_SYS_TASK_REVOKE_RIGHTS, child, rights);
}
static inline int64_t aether_call3(uint64_t number, uint64_t arg1, uint64_t arg2,
                                   uint64_t arg3) {
    return aether_syscall6(number, arg1, arg2, arg3, 0, 0, 0);
}
static inline int64_t aether_call4(uint64_t number, uint64_t arg1, uint64_t arg2,
                                   uint64_t arg3, uint64_t arg4) {
    return aether_syscall6(number, arg1, arg2, arg3, arg4, 0, 0);
}

static inline int64_t aether_task_children(struct aether_task_child_info *entries,
                                           size_t capacity) {
    return aether_call2(AETHER_SYS_TASK_CHILDREN, (uintptr_t)entries, capacity);
}
static inline int64_t aether_task_system_list(struct aether_task_system_info *entries,
                                              size_t capacity) {
    return aether_call2(AETHER_SYS_TASK_SYSTEM_LIST, (uintptr_t)entries, capacity);
}
static inline int64_t aether_memory_query(struct aether_memory_info *info) {
    return aether_call1(AETHER_SYS_MEMORY_INFO, (uintptr_t)info);
}

static inline void aether_write(const char *text, size_t length) {
    (void)aether_call2(AETHER_SYS_CONSOLE_WRITE, (uintptr_t)text, length);
}
static inline __attribute__((noreturn)) void aether_exit(int64_t status) {
    (void)aether_call1(AETHER_SYS_TASK_EXIT, (uint64_t)status);
    for (;;) __asm__ volatile("pause");
}

/* A new thread starts in the same address space and returns its result to
   TASK_WAIT. The kernel supplies a separate guarded stack. */
typedef uint64_t (*aether_thread_function)(void *argument);
int64_t aether_tls_initialize(void);
__attribute__((noreturn)) void aether_thread_start(uint64_t function, uint64_t argument);
static inline int64_t aether_thread_create(aether_thread_function function,
                                          void *argument, unsigned stack_pages) {
    return aether_call4(AETHER_SYS_THREAD_CREATE, (uintptr_t)aether_thread_start,
                        (uintptr_t)function, stack_pages, (uintptr_t)argument);
}
static inline int64_t aether_thread_join(uint64_t handle) {
    return aether_call1(AETHER_SYS_TASK_WAIT, handle);
}

/* Anonymous, zero-filled, writable and non-executable user pages. */
static inline void *aether_memory_map(size_t pages) {
    int64_t result = aether_call1(AETHER_SYS_MEMORY_MAP, pages);
    return result > 0 ? (void *)(uintptr_t)result : (void *)0;
}
static inline int64_t aether_memory_unmap(void *base) {
    return aether_call1(AETHER_SYS_MEMORY_UNMAP, (uintptr_t)base);
}

/* Private to the current address space. The word must be aligned and writable. */
static inline int64_t aether_futex_wait(uint32_t *word, uint32_t expected) {
    return aether_call2(AETHER_SYS_FUTEX_WAIT, (uintptr_t)word, expected);
}
static inline int64_t aether_futex_wake(uint32_t *word, unsigned count) {
    return aether_call2(AETHER_SYS_FUTEX_WAKE, (uintptr_t)word, count);
}

#endif
