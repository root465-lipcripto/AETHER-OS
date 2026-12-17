#include "include/aether.h"

static uint8_t data[65536];

#ifndef STORAGE_WRITE_DELAYED
static int64_t write_file(const char *name, unsigned length, unsigned size, unsigned value) {
    for (unsigned i = 0; i < size; ++i) data[i] = (uint8_t)(i * 13u + value);
    return aether_syscall6(AETHER_SYS_AFS_WRITE, (uintptr_t)name, length,
                           (uintptr_t)data, size, 0, 0);
}
#endif

static int check_file(const char *name, unsigned length, unsigned size, unsigned value) {
    for (unsigned i = 0; i < size; ++i) data[i] = 0;
    int64_t n = aether_syscall6(AETHER_SYS_AFS_READ, (uintptr_t)name, length, 0,
                                (uintptr_t)data, size, 0);
    if (n != size) return 0;
    for (unsigned i = 0; i < size; ++i)
        if (data[i] != (uint8_t)(i * 13u + value)) return 0;
    return 1;
}

#ifdef STORAGE_WRITE_DELAYED
static int64_t launch(void) {
    return aether_call3(AETHER_SYS_TASK_CREATE_WITH_RIGHTS, (uintptr_t)"worker", 6,
                        AETHER_TASK_RIGHT_AFS_READ | AETHER_TASK_RIGHT_AFS_WRITE);
}

static int start(int64_t child, uint8_t command) {
    uint8_t ack = 0;
    uint64_t sender = 0;
    return child > 0 && aether_call3(AETHER_SYS_IPC_SEND, child, (uintptr_t)&command, 1) == 1 &&
        aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM, (uintptr_t)&ack, 1,
                     (uintptr_t)&sender) == 1 && sender == (uint64_t)child && ack == command;
}

static int blocked(int64_t child) {
    uint64_t start_tick = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    uint64_t since = 0;
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - start_tick < 300u) {
        int64_t state = aether_call1(AETHER_SYS_TASK_STATUS, child);
        uint64_t now = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
        if (state == AETHER_TASK_STATUS_BLOCKED) {
            if (!since) since = now;
            if (now - since >= 4u) return 1;
        } else since = 0;
        if (state < 0 || state == AETHER_TASK_STATUS_EXITED) return 0;
        aether_call0(AETHER_SYS_YIELD);
    }
    return 0;
}
#endif

int aether_main(void) {
#ifdef STORAGE_WRITE_DELAYED
    int64_t writer = launch(), reader = launch();
    if (writer <= 0 || reader <= 0 || !start(writer, 1) || !blocked(writer) ||
        !start(reader, 0x80) || !blocked(reader)) goto failed;
    /* The writer has only touched unallocated blocks. A waiting reader must
       see the original file after cancellation. */
    uint64_t tick = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    while ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - tick < 3u)
        if (aether_call1(AETHER_SYS_TASK_STATUS, writer) != AETHER_TASK_STATUS_BLOCKED)
            goto failed;
    if (aether_call1(AETHER_SYS_TASK_TERMINATE, writer) != 0 ||
        aether_call1(AETHER_SYS_TASK_WAIT, writer) != -125 ||
        aether_call1(AETHER_SYS_TASK_WAIT, reader) != 0) goto failed;
    writer = launch();
    int64_t second = launch();
    if (writer <= 0 || second <= 0 || !start(writer, 1) || !blocked(writer) ||
        !start(second, 2) || !blocked(second) ||
        aether_call1(AETHER_SYS_TASK_WAIT, writer) != 0 ||
        aether_call1(AETHER_SYS_TASK_WAIT, second) != 0 ||
        !check_file("payload.bin", 11, 8193, 2)) goto failed;
    aether_write("AETHER ASYNC WRITE DELAY PASS\n", sizeof("AETHER ASYNC WRITE DELAY PASS\n") - 1);
#elif defined(STORAGE_WRITE_ERROR)
    if (write_file("payload.bin", 11, 8193, 1) != -AETHER_EIO ||
        !check_file("payload.bin", 11, 8193, 0) ||
        write_file("payload.bin", 11, 8193, 1) != 8193 ||
        !check_file("payload.bin", 11, 8193, 1)) goto failed;
    aether_write("AETHER ASYNC WRITE ERROR PASS\n", sizeof("AETHER ASYNC WRITE ERROR PASS\n") - 1);
#else
    if (write_file("payload.bin", 11, 8193, 1) != 8193 ||
        !check_file("payload.bin", 11, 8193, 1) ||
        write_file("large", 5, sizeof(data), 3) != sizeof(data) ||
        !check_file("large", 5, sizeof(data), 3) ||
        write_file("large", 5, 0, 0) != 0 ||
        !check_file("large", 5, 0, 0)) goto failed;
    aether_write("AETHER ASYNC WRITE NORMAL PASS\n", sizeof("AETHER ASYNC WRITE NORMAL PASS\n") - 1);
#endif
    return 0;
failed:
    aether_write("AETHER ASYNC WRITE FAILED\n", sizeof("AETHER ASYNC WRITE FAILED\n") - 1);
    return 1;
}
