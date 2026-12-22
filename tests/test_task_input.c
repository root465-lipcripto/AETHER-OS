#include "task_input.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    struct aether_task_input input = {0};
    uint8_t data[AETHER_SYSCALL_MAX_WRITE], byte;
    for (unsigned i = 0; i < sizeof(data); ++i) data[i] = (uint8_t)i;
    assert(!aether_task_input_read(&input, &byte));
    assert(aether_task_input_write(&input, 0, 1) == -(int64_t)AETHER_SYSERR_EFAULT);
    assert(aether_task_input_write(&input, data, sizeof(data)) == sizeof(data));
    assert(aether_task_input_write(&input, data, sizeof(data)) == sizeof(data));
    assert(aether_task_input_write(&input, data, 1) == -(int64_t)AETHER_SYSERR_EAGAIN);
    assert(input.count == AETHER_TASK_INPUT_CAPACITY);
    for (unsigned i = 0; i < 300; ++i) {
        assert(aether_task_input_read(&input, &byte));
        assert(byte == (uint8_t)i);
    }
    assert(aether_task_input_write(&input, data, sizeof(data)) == sizeof(data));
    assert(aether_task_input_write(&input, 0, 0) == 0 && input.closed);
    assert(aether_task_input_write(&input, data, 1) == -(int64_t)AETHER_SYSERR_EINVAL);
    for (unsigned i = 300; i < 768; ++i) {
        assert(aether_task_input_read(&input, &byte));
        assert(byte == (uint8_t)i);
    }
    assert(!aether_task_input_read(&input, &byte) && input.closed);
    puts("task input queue capacity, wraparound and EOF tests passed");
    return 0;
}
