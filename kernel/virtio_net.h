#ifndef AETHER_KERNEL_VIRTIO_NET_H
#define AETHER_KERNEL_VIRTIO_NET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AETHER_NET_MAX_FRAME_SIZE 1514u

bool aether_virtio_net_init(void);
bool aether_virtio_net_ready(void);
bool aether_virtio_net_mac(uint8_t mac_out[6]);
bool aether_virtio_net_transmit(const void *frame, size_t frame_length);
bool aether_virtio_net_receive(void *frame_out, size_t frame_capacity,
                               size_t *frame_length_out);
bool aether_virtio_net_test(void);

#endif
