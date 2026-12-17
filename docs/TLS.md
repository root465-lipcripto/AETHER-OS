# Thread-local storage

C AEX programs can declare variables with `_Thread_local` or GCC's
`__thread`. Each task receives its own initialized copy and zero-filled
storage for uninitialized variables. Threads still share ordinary globals
and the rest of their address space.

The build script links the C runtime and uses the x86-64 local-exec TLS
model. The linker collects `.tdata` and `.tbss` and exposes their boundaries.
Startup copies the initialized template into a guarded anonymous mapping,
leaves the remaining bytes zeroed, and sets the FS base. The thread helper
performs the same initialization before calling the supplied function.
Programs without TLS use no additional mapping. The kernel saves the base in
the task record and restores it when returning to user mode on any CPU.

The runtime supports alignment up to 64 bytes. The linker rejects larger
alignments. A TLS block consumes one of the 16 anonymous mapping slots and
must fit in a mapping of at most 256 pages. If initialization fails, the
task exits with `-ENOMEM` before entering the program or thread function.
An owned mapping cannot be directly unmapped. Reaping the task releases it,
including after forced termination. The final address-space teardown releases
all remaining mappings.

Raw thread entry points and assembly programs must initialize TLS themselves
when they use it. `TLS_SET` transfers an optional mapping to the task and
`TLS_GET` reports its base. See [Syscall ABI](SYSCALL_ABI.md) for ownership
rules. Dynamic linking, the general-dynamic TLS model and a POSIX pthread
runtime are not implemented.

## Verification

`make tls-qemu-test` boots BIOS and UEFI with 1, 2, 4 and 8 virtual CPUs.
The fixtures check initialized and zero-filled values, 64-byte alignment,
per-thread isolation across yields and preemption, FS restoration, protected
mapping ownership, and cleanup after termination. Separate fixtures cover
initialized-only and zero-only TLS. These checks use QEMU's AMD CPU model.
Physical AMD hardware remains unverified.
