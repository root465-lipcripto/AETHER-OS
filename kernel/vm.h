#ifndef AETHER_VM_H
#define AETHER_VM_H

#include <stdbool.h>
#include <stdint.h>
#include "boot_info.h"

#define AETHER_VM_DIRECT_MAP_LIMIT UINT64_C(0x100000000)
#define AETHER_VM_EFI_IDENTITY_LIMIT UINT64_C(0x8000000000)
#define AETHER_VM_PAGE_SIZE UINT64_C(4096)
#define AETHER_VM_WRITE (UINT64_C(1) << 1)
#define AETHER_VM_EXECUTE (UINT64_C(1) << 9)
#define AETHER_VM_NX (UINT64_C(1) << 63)
#define AETHER_VM_USER (UINT64_C(1) << 2)
#define AETHER_VM_USER_BASE UINT64_C(0x0000000100000000)
#define AETHER_VM_USER_LIMIT UINT64_C(0x0000008000000000)
#define AETHER_VM_KERNEL_REGION_BASE UINT64_C(0xffff800000000000)
#define AETHER_VM_KERNEL_REGION_LIMIT UINT64_C(0xffff800040000000)
#define AETHER_VM_MMIO_BASE UINT64_C(0xffff800040000000)
#define AETHER_VM_MMIO_LIMIT UINT64_C(0xffff800041000000)
#define AETHER_VM_REGION_MAX 32u

#define AETHER_VM_REGION_WRITE (UINT64_C(1) << 1)
#define AETHER_VM_REGION_EXECUTE AETHER_VM_EXECUTE

struct aether_vm_kernel_layout {
    uint64_t text_start;
    uint64_t text_end;
    uint64_t rodata_start;
    uint64_t rodata_end;
    uint64_t data_start;
    uint64_t data_end;
};

struct aether_vm_region {
    uint64_t reserved_base;
    uint64_t base;
    uint64_t end;
    uint64_t reserved_end;
    uint64_t flags;
};

struct aether_vm_space {
    uint64_t root_physical;
    uint64_t pdpt_physical;
    uint32_t region_count;
    struct aether_vm_region regions[AETHER_VM_REGION_MAX];
};

bool aether_vm_init(const struct aether_boot_info *boot_info,
                    uint64_t kernel_start, uint64_t kernel_size,
                    const struct aether_vm_kernel_layout *kernel_layout);
bool aether_vm_efi_runtime_ready(void);
bool aether_vm_efi_runtime_translate(uint64_t virtual_address,
                                    uint64_t *physical_address,
                                    uint64_t *flags);
bool aether_vm_selftest(void);
bool aether_vm_space_selftest(void);
bool aether_vm_kernel_region_selftest(void);
bool aether_vm_map_page(uint64_t virtual_address, uint64_t physical_address,
                        uint64_t flags);
bool aether_vm_unmap_page(uint64_t virtual_address);
/* Seal a reserved low-memory AP trampoline read-only and executable.
   Call before starting any secondary processor. */
bool aether_vm_seal_ap_trampoline(uint64_t physical_address);
/* Mark one existing identity-mapped device page uncacheable. */
bool aether_vm_mark_mmio(uint64_t physical_address);
/* Map a device register range uncacheable and NX. High physical BARs use
   a bounded shared kernel virtual arena. Mappings last for the boot. */
bool aether_vm_map_mmio(uint64_t physical_address, uint64_t length, uintptr_t *base_out);
bool aether_vm_translate(uint64_t virtual_address, uint64_t *physical_address,
                         uint64_t *flags);
/* Dynamic kernel regions are guarded, supervisor-only, and always NX. */
bool aether_vm_kernel_region_create(uint64_t page_count, uint64_t flags,
                                    uintptr_t *base_out);
bool aether_vm_kernel_region_destroy(uintptr_t base);
bool aether_vm_kernel_region_translate(uintptr_t virtual_address,
                                       uint64_t *physical_address,
                                       uint64_t *flags);
#if AETHER_TEST_TLB == 1
/* Test-only replacement of the sole page of a writable kernel region. */
bool aether_vm_test_replace_kernel_page(uintptr_t base, uint64_t physical);
#endif
bool aether_vm_space_create(struct aether_vm_space *space);
/* Reserve a page-aligned user region and optional unmapped guard pages. */
bool aether_vm_space_region_add(struct aether_vm_space *space,
                                uint64_t base, uint64_t page_count,
                                uint64_t flags, uint32_t guard_before_pages,
                                uint32_t guard_after_pages);
/* Unmaps region pages and releases the reservation; data frames stay caller-owned. */
bool aether_vm_space_region_remove(struct aether_vm_space *space,
                                   uint64_t base);
/* Maps a caller-owned frame inside a reserved region with matching permissions. */
bool aether_vm_space_map_page(struct aether_vm_space *space,
                              uint64_t virtual_address,
                              uint64_t physical_address, uint64_t flags);
bool aether_vm_space_unmap_page(struct aether_vm_space *space,
                                uint64_t virtual_address);
bool aether_vm_space_translate(const struct aether_vm_space *space,
                               uint64_t virtual_address,
                               uint64_t *physical_address, uint64_t *flags);
bool aether_vm_space_activate(const struct aether_vm_space *space);
void aether_vm_activate_kernel(void);
/* Destroys page tables and roots; mapped data frames remain caller-owned. */
bool aether_vm_space_destroy(struct aether_vm_space *space);

#endif
