#ifndef AETHER_UDP4_SOCKET_TEST_SYSCALLS_H
#define AETHER_UDP4_SOCKET_TEST_SYSCALLS_H
#include "include/aether.h"
int64_t udp4_test_call0(uint64_t number);
int64_t udp4_test_call3(uint64_t number, uint64_t arg1, uint64_t arg2, uint64_t arg3);
#define aether_call0 udp4_test_call0
#define aether_call3 udp4_test_call3
#endif
