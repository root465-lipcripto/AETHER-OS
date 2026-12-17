#ifndef AETHER_SERVICE_REGISTRY_H
#define AETHER_SERVICE_REGISTRY_H

#include "aether.h"

#define AETHER_REGISTRY_MAGIC UINT32_C(0x41535231)
#define AETHER_REGISTRY_LOOKUP 1u
#define AETHER_REGISTRY_CONNECT 2u
#define AETHER_REGISTRY_DISCONNECT 3u
#define AETHER_REGISTRY_REPLY UINT32_C(0x80000000)

struct aether_registry_request {
    uint32_t magic, operation;
    char name[56];
};
struct aether_registry_reply {
    uint32_t magic, operation;
    int64_t status;
    uint64_t peer;
    uint64_t reserved[5];
};
_Static_assert(sizeof(struct aether_registry_request) == 64, "registry request size");
_Static_assert(sizeof(struct aether_registry_reply) == 64, "registry reply size");

/* Nonblocking send. The caller handles EAGAIN and dispatches replies by sender. */
static inline int64_t aether_registry_request(uint64_t supervisor, uint32_t operation,
                                               const char *name) {
    if (!supervisor || !name || operation < AETHER_REGISTRY_LOOKUP ||
        operation > AETHER_REGISTRY_DISCONNECT) return -AETHER_EINVAL;
    struct aether_registry_request request;
    request.magic = AETHER_REGISTRY_MAGIC; request.operation = operation;
    size_t i = 0;
    for (; i < sizeof(request.name) && name[i]; ++i) request.name[i] = name[i];
    if (!i || (i == sizeof(request.name) && name[i])) return -AETHER_EINVAL;
    for (; i < sizeof(request.name); ++i) request.name[i] = 0;
    return aether_call3(AETHER_SYS_IPC_SEND, supervisor, (uintptr_t)&request, sizeof(request));
}

static inline bool aether_registry_reply_valid(const struct aether_registry_reply *reply,
                                                uint64_t sender, uint64_t supervisor,
                                                uint32_t operation) {
    return reply && supervisor && sender == supervisor && reply->magic == AETHER_REGISTRY_MAGIC &&
           reply->operation == (operation | AETHER_REGISTRY_REPLY);
}

#endif
