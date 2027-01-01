#include "../userspace/include/aether.h"

/* The desktop terminal intentionally does not delegate these system rights
   to ordinary jobs. */
int64_t aether_main(void) {
    int64_t result = aether_task_system_list(0, 0);
    if (result != -AETHER_EACCES) return 1;
    if (aether_memory_query(0) != -AETHER_EACCES) return 2;
    if (aether_call0(AETHER_SYS_REBOOT) != -AETHER_EACCES) return 3;
    if (aether_call0(AETHER_SYS_POWEROFF) != -AETHER_EACCES) return 4;
    aether_write("SYSTEM_TASKS, MEMORY_INFO, REBOOT and POWEROFF denied to child as expected.\n",
                 sizeof("SYSTEM_TASKS, MEMORY_INFO, REBOOT and POWEROFF denied to child as expected.\n") - 1u);
    return 0;
}
