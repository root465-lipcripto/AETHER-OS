#include "../userspace/include/aether.h"

/* The desktop terminal intentionally does not delegate SYSTEM_TASKS to jobs. */
int64_t aether_main(void) {
    int64_t result = aether_task_system_list(0, 0);
    if (result != -AETHER_EACCES) return 1;
    aether_write("SYSTEM_TASKS denied to child as expected.\n",
                 sizeof("SYSTEM_TASKS denied to child as expected.\n") - 1u);
    return 0;
}
