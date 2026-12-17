#ifndef AETHER_NEIGHBOR_PROTOCOL_H
#define AETHER_NEIGHBOR_PROTOCOL_H
#include <stdint.h>

/* IPC payloads are byte arrays to keep the wire layout independent of alignment. */
#define AETHER_NEIGHBOR_RESOLVE 1u
#define AETHER_NEIGHBOR_RESULT 2u
#define AETHER_NEIGHBOR_CONFIRM 3u
#define AETHER_NEIGHBOR_OK 0u
#define AETHER_NEIGHBOR_INVALID 1u
#define AETHER_NEIGHBOR_TIMEOUT 2u
#define AETHER_NEIGHBOR_IO_ERROR 3u
struct aether_neighbor_request {
    uint8_t operation;
    uint8_t address[16];
};
struct aether_neighbor_confirmation {
    uint8_t operation;
    uint8_t address[16];
    uint8_t mac[6];
};
struct aether_neighbor_result {
    uint8_t operation;
    uint8_t status;
    uint8_t mac[6];
};
#endif
