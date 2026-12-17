#ifndef AETHER_UDP_PROTOCOL_H
#define AETHER_UDP_PROTOCOL_H
#include <stdint.h>
#define AETHER_UDP_BIND 10u
#define AETHER_UDP_BIND_RESULT 11u
#define AETHER_UDP_SEND 12u
#define AETHER_UDP_SEND_RESULT 13u
#define AETHER_UDP_DATAGRAM 14u
#define AETHER_UDP_CLOSE 15u
#define AETHER_UDP_CLOSE_RESULT 16u
#define AETHER_UDP_OK 0u
#define AETHER_UDP_INVALID 1u
#define AETHER_UDP_BUSY 2u
#define AETHER_UDP_NO_ROUTE 3u
#define AETHER_UDP_TIMEOUT 4u
#define AETHER_UDP_IO_ERROR 5u
#define AETHER_UDP_PAYLOAD_MAX 40u
/* Ports are big endian. Send and datagram messages end with up to 40 payload bytes. */
/* BIND and CLOSE are [op, port_hi, port_lo] and [op], respectively.
   SEND is [op, destination IPv6, destination port, payload].
   DATAGRAM is [op, source IPv6, source port, destination port, payload].
   Results are [result op, status]. Each task may bind one port. */
#endif
