#ifndef AETHER_UDP4_SOCKET_H
#define AETHER_UDP4_SOCKET_H

#include "include/aether.h"
#include "include/ipv4_udp_protocol.h"

struct aether_udp4_socket {
    uint64_t service;
    uint16_t local_port;
    bool bound;
};

struct aether_udp4_datagram {
    uint8_t source[4];
    uint16_t source_port, destination_port;
    size_t length;
    uint8_t payload[AETHER_IPV4_UDP_PAYLOAD_MAX];
};

int aether_udp4_bind(struct aether_udp4_socket *socket, uint64_t service, uint16_t port);
int aether_udp4_close(struct aether_udp4_socket *socket);
int aether_udp4_send(struct aether_udp4_socket *socket, const uint8_t destination[4],
                     uint16_t port, const void *payload, size_t length);
int aether_udp4_receive(struct aether_udp4_socket *socket, struct aether_udp4_datagram *datagram);

#endif
