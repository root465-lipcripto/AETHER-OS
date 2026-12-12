#include "include/aether.h"

static const char service_name[] = "compositor";
static const char client_name[] = "window-demo";
static uint64_t service_handle;
static uint64_t client_handle;
static uint64_t service_bootstrap;
static char command[16];

static int64_t fail(const char *message, size_t length) {
    aether_write(message, length);
    return 1;
}

int64_t aether_main(void) {
    if (aether_call0(AETHER_SYS_ABI_VERSION) != 1)
        return fail("AETHER USER DISPLAY MANAGER ABI FAILED\n",
                    sizeof("AETHER USER DISPLAY MANAGER ABI FAILED\n") - 1u);

    int64_t result = aether_call3(AETHER_SYS_TASK_CREATE_WITH_RIGHTS,
        (uintptr_t)service_name, sizeof(service_name) - 1u, 0);
    if (result <= 0)
        return fail("AETHER USER DISPLAY SERVICE CREATE FAILED\n",
                    sizeof("AETHER USER DISPLAY SERVICE CREATE FAILED\n") - 1u);
    service_handle = (uint64_t)result;

    result = aether_call3(AETHER_SYS_TASK_CREATE_WITH_RIGHTS,
        (uintptr_t)client_name, sizeof(client_name) - 1u, 0);
    if (result <= 0) {
        (void)aether_call1(AETHER_SYS_TASK_TERMINATE, service_handle);
        return fail("AETHER USER DISPLAY CLIENT CREATE FAILED\n",
                    sizeof("AETHER USER DISPLAY CLIENT CREATE FAILED\n") - 1u);
    }
    client_handle = (uint64_t)result;

    if (aether_call2(AETHER_SYS_IPC_GRANT, service_handle, client_handle) != 0 ||
        aether_call2(AETHER_SYS_IPC_GRANT, client_handle, service_handle) != 0) {
        (void)aether_call1(AETHER_SYS_TASK_TERMINATE, client_handle);
        (void)aether_call1(AETHER_SYS_TASK_TERMINATE, service_handle);
        return fail("AETHER USER DISPLAY IPC GRANT FAILED\n",
                    sizeof("AETHER USER DISPLAY IPC GRANT FAILED\n") - 1u);
    }

    service_bootstrap = service_handle;
    if (aether_call3(AETHER_SYS_IPC_SEND, client_handle,
                     (uintptr_t)&service_bootstrap,
                     sizeof(service_bootstrap)) != (int64_t)sizeof(service_bootstrap)) {
        (void)aether_call1(AETHER_SYS_TASK_TERMINATE, client_handle);
        (void)aether_call1(AETHER_SYS_TASK_TERMINATE, service_handle);
        return fail("AETHER USER DISPLAY BOOTSTRAP FAILED\n",
                    sizeof("AETHER USER DISPLAY BOOTSTRAP FAILED\n") - 1u);
    }

    if (aether_call1(AETHER_SYS_TASK_WAIT, client_handle) != 0) {
        (void)aether_call1(AETHER_SYS_TASK_TERMINATE, service_handle);
        return fail("AETHER USER DISPLAY CLIENT FAILED\n",
                    sizeof("AETHER USER DISPLAY CLIENT FAILED\n") - 1u);
    }
    aether_write("AETHER USER COMPOSITOR WINDOW READY\n",
                 sizeof("AETHER USER COMPOSITOR WINDOW READY\n") - 1u);

    int64_t input = aether_call2(AETHER_SYS_CONSOLE_READ,
                                 (uintptr_t)command, sizeof(command));
    if (input < 0) {
        (void)aether_call1(AETHER_SYS_TASK_TERMINATE, service_handle);
        return fail("AETHER USER DISPLAY MANAGER INPUT FAILED\n",
                    sizeof("AETHER USER DISPLAY MANAGER INPUT FAILED\n") - 1u);
    }
    (void)aether_call1(AETHER_SYS_TASK_TERMINATE, service_handle);
    if (aether_call1(AETHER_SYS_TASK_WAIT, service_handle) != -125)
        return fail("AETHER USER DISPLAY SERVICE CLEANUP FAILED\n",
                    sizeof("AETHER USER DISPLAY SERVICE CLEANUP FAILED\n") - 1u);
    aether_write("AETHER USER DISPLAY MANAGER STOPPED\n",
                 sizeof("AETHER USER DISPLAY MANAGER STOPPED\n") - 1u);
    return 0;
}
