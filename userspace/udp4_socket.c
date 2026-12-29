#include "udp4_socket.h"

static uint16_t read16(const uint8_t *bytes) {
    return (uint16_t)((uint16_t)bytes[0] << 8 | bytes[1]);
}

static void write16(uint8_t *bytes, uint16_t value) {
    bytes[0] = (uint8_t)(value >> 8);
    bytes[1] = (uint8_t)value;
}

static int exchange(uint64_t service, const uint8_t *request, size_t request_size,
                    uint8_t *reply, size_t reply_capacity) {
    if (!service || !request || !request_size || !reply || !reply_capacity) return -1;
    uint64_t started = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    for (;;) {
        int64_t sent = aether_call3(AETHER_SYS_IPC_SEND, service, (uintptr_t)request, request_size);
        if (sent == -AETHER_EAGAIN) {
            if ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - started >= AETHER_CLOCK_HZ) return -1;
            (void)aether_call0(AETHER_SYS_YIELD);
            continue;
        }
        if (sent != (int64_t)request_size) return -1;
        break;
    }
    uint64_t sender = 0;
    int64_t received = aether_call3(AETHER_SYS_IPC_RECEIVE_BLOCKING_FROM,
        (uintptr_t)reply, reply_capacity, (uintptr_t)&sender);
    if (sender != service || received < 2 || (uint64_t)received > reply_capacity) return -1;
    return (int)received;
}

static int command(struct aether_udp4_socket *socket, uint8_t *request, size_t request_size,
                   uint8_t *reply, size_t reply_capacity, uint8_t operation) {
    int size = exchange(socket->service, request, request_size, reply, reply_capacity);
    if (size < 2 || reply[0] != operation + 1) return AETHER_UDP_IO_ERROR;
    return reply[1];
}

int aether_udp4_bind(struct aether_udp4_socket *socket, uint64_t service, uint16_t port) {
    if (!socket || !service || !port || socket->bound) return AETHER_UDP_INVALID;
    uint8_t request[3] = {AETHER_IPV4_UDP_BIND_QUEUED};
    uint8_t reply[8];
    write16(request + 1, port);
    int size = exchange(service, request, sizeof(request), reply, sizeof(reply));
    if (size != 2 || reply[0] != AETHER_IPV4_UDP_BIND_QUEUED_RESULT) return AETHER_UDP_IO_ERROR;
    if (reply[1] == AETHER_UDP_OK) *socket = (struct aether_udp4_socket){service, port, true};
    return reply[1];
}

int aether_udp4_close(struct aether_udp4_socket *socket) {
    if (!socket || !socket->bound) return AETHER_UDP_INVALID;
    uint8_t request = AETHER_IPV4_UDP_CLOSE, reply[8];
    int size = exchange(socket->service, &request, sizeof(request), reply, sizeof(reply));
    if (size != 2 || reply[0] != AETHER_IPV4_UDP_CLOSE_RESULT) return AETHER_UDP_IO_ERROR;
    if (reply[1] == AETHER_UDP_OK) *socket = (struct aether_udp4_socket){0};
    return reply[1];
}

int aether_udp4_send(struct aether_udp4_socket *socket, const uint8_t destination[4],
                     uint16_t port, const void *payload, size_t length) {
    if (!socket || !socket->bound || !destination || !port ||
        length > AETHER_IPV4_UDP_QUEUED_MAX || (!payload && length)) return AETHER_UDP_INVALID;
    if (length <= AETHER_IPV4_UDP_PAYLOAD_MAX) {
    uint8_t request[7 + AETHER_IPV4_UDP_PAYLOAD_MAX] = {AETHER_IPV4_UDP_SEND};
    uint8_t reply[8];
    for (unsigned i = 0; i < 4; ++i) request[1 + i] = destination[i];
    write16(request + 5, port);
    const uint8_t *data = payload;
    for (size_t i = 0; i < length; ++i) request[7 + i] = data[i];
    uint64_t started = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    for (;;) {
        int size = exchange(socket->service, request, 7 + length, reply, sizeof(reply));
        if (size != 2 || reply[0] != AETHER_IPV4_UDP_SEND_RESULT) return AETHER_UDP_IO_ERROR;
        if (reply[1] != AETHER_IPV4_UDP_NEIGHBOR_PENDING) return reply[1];
        if ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - started >= AETHER_CLOCK_HZ)
            return AETHER_UDP_TIMEOUT;
        (void)aether_call0(AETHER_SYS_YIELD);
    }
    }
    const uint8_t *data = payload;
    uint64_t started = (uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS);
    for (;;) {
        uint8_t request[9] = {AETHER_IPV4_UDP_BEGIN}, reply[64];
        for (unsigned i = 0; i < 4; ++i) request[1 + i] = destination[i];
        write16(request + 5, port); write16(request + 7, (uint16_t)length);
        int status = command(socket, request, sizeof(request), reply, sizeof(reply), AETHER_IPV4_UDP_BEGIN);
        if (status != AETHER_UDP_OK) return status;
        size_t offset = 0;
        while (offset < length) {
            size_t count = length - offset;
            if (count > AETHER_UDP_CHUNK_MAX) count = AETHER_UDP_CHUNK_MAX;
            uint8_t chunk[64] = {AETHER_IPV4_UDP_CHUNK};
            write16(chunk + 1, (uint16_t)offset);
            for (size_t i = 0; i < count; ++i) chunk[3 + i] = data[offset + i];
            status = command(socket, chunk, 3 + count, reply, sizeof(reply), AETHER_IPV4_UDP_CHUNK);
            if (status != AETHER_UDP_OK) { (void)command(socket, (uint8_t[]){AETHER_IPV4_UDP_CANCEL}, 1,
                    reply, sizeof(reply), AETHER_IPV4_UDP_CANCEL); return status; }
            offset += count;
        }
        status = command(socket, (uint8_t[]){AETHER_IPV4_UDP_COMMIT}, 1, reply, sizeof(reply),
                         AETHER_IPV4_UDP_COMMIT);
        if (status == AETHER_UDP_NO_ROUTE) return status;
        if (status != AETHER_IPV4_UDP_NEIGHBOR_PENDING) return status;
        if ((uint64_t)aether_call0(AETHER_SYS_CLOCK_TICKS) - started >= AETHER_CLOCK_HZ)
            return AETHER_UDP_TIMEOUT;
        (void)aether_call0(AETHER_SYS_YIELD);
    }
}

int aether_udp4_receive(struct aether_udp4_socket *socket, struct aether_udp4_datagram *datagram) {
    if (!socket || !socket->bound || !datagram) return AETHER_UDP_INVALID;
    uint8_t request = AETHER_IPV4_UDP_RECV, reply[64];
    int size = exchange(socket->service, &request, sizeof(request), reply, sizeof(reply));
    if (size < 2 || reply[0] != AETHER_IPV4_UDP_RECV_RESULT) return AETHER_UDP_IO_ERROR;
    if (reply[1] != AETHER_UDP_OK) return reply[1];
    if (size != 12) return AETHER_UDP_IO_ERROR;
    uint16_t length = read16(reply + 10);
    uint16_t destination_port = read16(reply + 8);
    uint16_t source_port = read16(reply + 6);
    if (length > AETHER_IPV4_UDP_QUEUED_MAX || !source_port ||
        destination_port != socket->local_port) return AETHER_UDP_IO_ERROR;
    for (unsigned i = 0; i < 4; ++i) datagram->source[i] = reply[2 + i];
    datagram->source_port = source_port;
    datagram->destination_port = destination_port;
    datagram->length = length;
    size_t offset = 0;
    while (offset < length) {
        uint8_t read_request[3] = {AETHER_IPV4_UDP_READ}, read_reply[64];
        write16(read_request + 1, (uint16_t)offset);
        int read_size = exchange(socket->service, read_request, sizeof(read_request), read_reply,
                                 sizeof(read_reply));
        if (read_size < 4 || read_reply[0] != AETHER_IPV4_UDP_READ_RESULT ||
            read_reply[1] != AETHER_UDP_OK || read16(read_reply + 2) != offset ||
            (size_t)(read_size - 4) > length - offset || !read_size) return AETHER_UDP_IO_ERROR;
        size_t count = (size_t)read_size - 4;
        for (size_t i = 0; i < count; ++i) datagram->payload[offset + i] = read_reply[4 + i];
        offset += count;
    }
    uint8_t release = AETHER_IPV4_UDP_RELEASE, release_reply[8];
    int release_size = exchange(socket->service, &release, 1, release_reply, sizeof(release_reply));
    if (release_size != 2 || release_reply[0] != AETHER_IPV4_UDP_RELEASE_RESULT ||
        release_reply[1] != AETHER_UDP_OK) return AETHER_UDP_IO_ERROR;
    return AETHER_UDP_OK;
}
