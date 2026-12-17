#ifndef AETHER_SERVICE_CONTROL_H
#define AETHER_SERVICE_CONTROL_H
#include <stdint.h>
#define AETHER_SERVICE_CONTROL_MAGIC UINT32_C(0x41535631)
#define AETHER_SERVICE_STATUS 1u
#define AETHER_SERVICE_STOP 2u
#define AETHER_SERVICE_START 3u
#define AETHER_SERVICE_RESTART 4u
#define AETHER_SERVICE_SHUTDOWN 5u
struct aether_service_control {
    uint32_t magic, operation;
    char name[56];
};
_Static_assert(sizeof(struct aether_service_control) == 64, "service control size");
#endif
