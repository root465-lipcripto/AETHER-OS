#ifndef AETHER_UDP_TEST_SYSCALLS_H
#define AETHER_UDP_TEST_SYSCALLS_H
#include "include/aether.h"
int64_t udp_test_call1(uint64_t number, uint64_t arg1);
int64_t udp_test_call3(uint64_t number, uint64_t arg1, uint64_t arg2, uint64_t arg3);
#define aether_call1 udp_test_call1
#define aether_call3 udp_test_call3
#endif
