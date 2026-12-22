#ifndef AETHER_TASK_INPUT_H
#define AETHER_TASK_INPUT_H

#include <stdbool.h>
#include <stdint.h>
#include "syscall.h"

/* The kernel lock serializes producers, consumers and close. */
struct aether_task_input {
    uint32_t head, count;
    bool closed;
    uint8_t bytes[AETHER_TASK_INPUT_CAPACITY];
};

static inline int64_t aether_task_input_write(struct aether_task_input *input,
                                             const volatile uint8_t *bytes,
                                             uint32_t length) {
    if (input->closed) return -(int64_t)AETHER_SYSERR_EINVAL;
    if (length > AETHER_SYSCALL_MAX_WRITE) return -(int64_t)AETHER_SYSERR_E2BIG;
    if (length > AETHER_TASK_INPUT_CAPACITY - input->count)
        return -(int64_t)AETHER_SYSERR_EAGAIN;
    if (!length) {
        input->closed = true;
        return 0;
    }
    if (!bytes) return -(int64_t)AETHER_SYSERR_EFAULT;
    for (uint32_t i = 0; i < length; ++i) {
        uint32_t at = (input->head + input->count) % AETHER_TASK_INPUT_CAPACITY;
        input->bytes[at] = bytes[i];
        ++input->count;
    }
    return length;
}

static inline bool aether_task_input_read(struct aether_task_input *input, uint8_t *byte) {
    if (!input->count) return false;
    *byte = input->bytes[input->head];
    input->head = (input->head + 1u) % AETHER_TASK_INPUT_CAPACITY;
    --input->count;
    return true;
}

#endif
