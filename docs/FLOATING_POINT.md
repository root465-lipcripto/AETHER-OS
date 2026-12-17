# Floating-point and SIMD state

AETHER saves and restores the x87, MMX, MXCSR and XMM0–15 state of each
scheduled user task with FXSAVE64 and FXRSTOR64. A new task starts with an
empty x87 stack, default control words and zeroed register storage.

The kernel is compiled with general registers only. It saves user state on
entry from user mode before dispatch and restores the selected task's state
before returning to user mode. Kernel-only interrupts and TLB shootdowns
do not use floating-point registers. Each CPU initializes its own control
registers before scheduling.

On CPUs that report AMD FFXSR, the kernel clears EFER.FFXSR and verifies the
bit is clear. That mode can omit XMM registers during ring-0 saves and
restores. The restore path also executes FNINIT before FXRSTOR64 to avoid
retaining previous x87 pointer fields on affected processors.

The C build script enables SSE2 and disables AVX. The kernel leaves
CR4.OSXSAVE clear. AVX, AVX-512 and other extended XSAVE components require
a future XSAVE implementation and are currently unavailable.

## Verification

`make fpu-qemu-test` boots BIOS and UEFI with 1, 2, 4 and 8 virtual CPUs.
Four threads keep distinct x87 and full-width XMM values and different
rounding modes live across timer preemption and repeated system calls.
The fixture also checks initial register state and x87 pointer fields, and
runs C double arithmetic. QEMU results do not establish behavior on physical
AMD processors.
