#ifndef AETHER_IPC_QUEUE_H
#define AETHER_IPC_QUEUE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "syscall.h"

struct aether_ipc_message {
    uint64_t sender;
    uint32_t length;
    uint8_t bytes[AETHER_SYSCALL_MAX_MESSAGE];
};
struct aether_ipc_queue {
    struct aether_ipc_message messages[AETHER_IPC_QUEUE_CAPACITY];
    uint32_t head, count;
};
static inline const struct aether_ipc_message *aether_ipc_queue_front(
    const struct aether_ipc_queue *queue) {
    return queue->count ? &queue->messages[queue->head] : 0;
}
static inline bool aether_ipc_queue_push(struct aether_ipc_queue *queue,
    uint64_t sender, const volatile uint8_t *bytes, size_t length) {
    if (queue->count >= AETHER_IPC_QUEUE_CAPACITY || length > AETHER_SYSCALL_MAX_MESSAGE)
        return false;
    uint32_t tail = (queue->head + queue->count) % AETHER_IPC_QUEUE_CAPACITY;
    struct aether_ipc_message *message = &queue->messages[tail];
    message->sender = sender;
    message->length = (uint32_t)length;
    for (size_t i = 0; i < length; ++i) message->bytes[i] = bytes[i];
    ++queue->count;
    return true;
}
static inline void aether_ipc_queue_pop(struct aether_ipc_queue *queue) {
    if (!queue->count) return;
    struct aether_ipc_message *message = &queue->messages[queue->head];
    message->sender = 0; message->length = 0;
    queue->head = (queue->head + 1u) % AETHER_IPC_QUEUE_CAPACITY;
    --queue->count;
}
#endif
