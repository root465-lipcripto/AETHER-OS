#ifndef AETHER_KERNEL_LOCK_H
#define AETHER_KERNEL_LOCK_H
/* Interrupt gates enter with IF clear. Hold this lock across kernel dispatch
   and until the return frame has been moved onto the selected kernel stack. */
void aether_kernel_lock(void);
void aether_kernel_unlock(void);
#endif
