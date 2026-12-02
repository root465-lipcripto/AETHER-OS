#ifndef AETHER_SYSCALL_H
#define AETHER_SYSCALL_H

#include <stdint.h>

/* AETHER x86-64 syscall ABI v1, entered through the DPL-3 int 0x80 gate.
   RAX selects the operation; arguments use RDI, RSI, RDX, R10, R8, and R9.
   Results replace RAX. Errors are returned as negative AETHER_SYSERR_* values. */
#define AETHER_SYSCALL_ABI_VERSION 1u
#define AETHER_SYSCALL_ABI_VERSION_GET 0u
#define AETHER_SYSCALL_CONSOLE_WRITE 1u
#define AETHER_SYSCALL_YIELD 2u
#define AETHER_SYSCALL_IPC_SEND 3u
#define AETHER_SYSCALL_IPC_RECEIVE 4u
#define AETHER_SYSCALL_EXIT 5u
#define AETHER_SYSCALL_MAX_WRITE 256u
#define AETHER_SYSCALL_MAX_MESSAGE 64u

#define AETHER_SYSERR_E2BIG 7u
#define AETHER_SYSERR_EFAULT 14u
#define AETHER_SYSERR_EINVAL 22u
#define AETHER_SYSERR_ENOSYS 38u
#define AETHER_SYSERR_EAGAIN 11u
#define AETHER_SYSERR_EBADF 9u

#endif
