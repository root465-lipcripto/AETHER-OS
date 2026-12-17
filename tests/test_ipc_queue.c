#include "ipc_queue.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    struct aether_ipc_queue q = {0};
    assert(!aether_ipc_queue_front(&q));
    for (uint8_t i = 0; i < AETHER_IPC_QUEUE_CAPACITY; ++i)
        assert(aether_ipc_queue_push(&q, 100u + i, &i, 1));
    uint8_t extra = 99;
    assert(!aether_ipc_queue_push(&q, 200, &extra, 1));
    for (uint8_t i = 0; i < 4; ++i) {
        const struct aether_ipc_message *m = aether_ipc_queue_front(&q);
        assert(m && m->sender == 100u + i && m->length == 1 && m->bytes[0] == i);
        aether_ipc_queue_pop(&q);
    }
    for (uint8_t i = 0; i < 4; ++i) assert(aether_ipc_queue_push(&q, 200u + i, &extra, 1));
    for (uint8_t i = 4; i < 8; ++i) {
        assert(aether_ipc_queue_front(&q)->sender == 100u + i); aether_ipc_queue_pop(&q);
    }
    for (uint8_t i = 0; i < 4; ++i) {
        assert(aether_ipc_queue_front(&q)->sender == 200u + i); aether_ipc_queue_pop(&q);
    }
    assert(!aether_ipc_queue_front(&q));
    uint8_t data[AETHER_SYSCALL_MAX_MESSAGE + 1u] = {0};
    assert(!aether_ipc_queue_push(&q, 1, data, sizeof(data)));
    assert(aether_ipc_queue_push(&q, 1, data, AETHER_SYSCALL_MAX_MESSAGE));
    assert(aether_ipc_queue_front(&q)->length == AETHER_SYSCALL_MAX_MESSAGE);
    aether_ipc_queue_pop(&q);
    assert(aether_ipc_queue_push(&q, 2, 0, 0));
    assert(aether_ipc_queue_front(&q)->length == 0);
    aether_ipc_queue_pop(&q); aether_ipc_queue_pop(&q);
    puts("IPC FIFO capacity, ordering and wrap tests passed");
    return 0;
}
