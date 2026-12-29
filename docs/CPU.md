# CPU identification and baseline

AETHER reads CPUID on the bootstrap processor before initializing the FPU.
The kernel requires x87, PAE, PSE, FXSR, SSE, SSE2, NX and long mode. It
halts with `AETHER CPU baseline unsupported` when a required feature is
missing. BIOS may reject a processor earlier in the loader.

The boot log reports the processor family, model, stepping, feature mask,
address widths, and available topology. The vendor and optional brand string
come from CPUID. Feature bits describe hardware capabilities. They do not
indicate that the kernel has enabled or supports every instruction. In
particular, AVX state is not managed and AVX remains disabled by the FPU
setup.

## Topology

On AMD, the decoder uses leaf 0x8000001E only when the maximum extended leaf
and the TopologyExtensions bit permit it. This provides the extended APIC
ID, threads per core, node ID and nodes per package. Otherwise the decoder
tries the standard extended topology leaves 0x1F and 0x0B. If neither provides
a valid SMT level, the log identifies the legacy source and reports zero
threads per core as unknown.

The legacy logical-per-package field comes from CPUID leaf 1. It is a
reported capacity and can be incomplete on large systems. The ACPI MADT
provides the separate firmware processor inventory used by SMP. The
current SMP startup uses xAPIC IDs below 255. x2APIC startup and full
multi-node scheduling remain unimplemented.

Feature-mask bits from low to high are x87, PAE, FXSR, SSE, SSE2, NX, long
mode, invariant TSC, AMD SVM, AVX, RDSEED and PSE.

## Verification

Run `make cpu-test` for synthetic AMD and Intel CPUID fixtures, missing
features, malformed topology and fallback. Run `make cpu-qemu-test` for
BIOS and UEFI boots with EPYC-v1 through EPYC-v4 and EPYC-Genoa-v1 profiles,
plus Nehalem, and a BIOS boot without NX. QEMU reports family 23 for the
EPYC-v1 through v4 profiles and family 25 for its Genoa profile. These are
QEMU-defined CPUID profiles; they do not identify or emulate a specific
physical Ryzen or EPYC processor. On an AMD Linux host with KVM,
`make host-kvm-test` checks that
BIOS and UEFI boots receive the host's brand, family, model and stepping and
bring four virtual CPUs online. It enables `topoext` and configures a
two-core/two-thread guest topology to exercise the AMD leaf decoder. QEMU
generates those guest topology values; they are not a physical core map.
These QEMU tests check the reported vendor, family, baseline and topology.
On 2026-12-27, the host-KVM test passed BIOS and UEFI on an AMD Ryzen Z2 A
(family 23, model 144, stepping 2), with four virtual CPUs and AMD
TopologyExtensions enabled.

The QEMU TCG and default Ryzen Z2 A KVM configurations use the standard
extended topology fallback. The explicit host-KVM target exposes QEMU's AMD
TopologyExtensions leaf and checks the decoder against a configured 2x2
guest. The synthetic fixture separately covers malformed AMD topology data.
Bare-metal AMD processor behavior remains unverified.

## References

- [AMD Family 17h processor programming reference](https://www.amd.com/content/dam/amd/en/documents/processor-tech-docs/programmer-references/55803-ppr-family-17h-model-31h-b0-processors.pdf)
- [Intel architecture programming reference](https://www.intel.com/content/dam/develop/external/us/en/documents/architecture-instruction-set-extensions-programming-reference-737410.pdf)
