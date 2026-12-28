#include "vm.h"
#include "memory.h"
#include "tlb.h"

#define VM_PRESENT UINT64_C(0x001)
#define VM_WRITABLE UINT64_C(0x002)
#define VM_USER UINT64_C(0x004)
#define VM_WRITE_THROUGH UINT64_C(0x008)
#define VM_CACHE_DISABLE UINT64_C(0x010)
#define VM_ACCESSED UINT64_C(0x020)
#define VM_DIRTY UINT64_C(0x040)
#define VM_LARGE UINT64_C(0x080)
#define VM_GLOBAL UINT64_C(0x100)
#define VM_EXECUTE_POLICY UINT64_C(0x200)
#define VM_NX (UINT64_C(1) << 63)
#define VM_CR4_LA57 (UINT64_C(1) << 12)
#define VM_CR4_PGE (UINT64_C(1) << 7)
#define VM_CR4_PCIDE (UINT64_C(1) << 17)
#define VM_ADDRESS_MASK UINT64_C(0x000ffffffffff000)
#define VM_LARGE_ADDRESS_MASK UINT64_C(0x000fffffffe00000)
#define VM_LARGE_PAGE_SIZE UINT64_C(0x200000)
#define VM_PAGE_SIZE AETHER_VM_PAGE_SIZE
#define VM_DIRECTORY_COUNT 512u
#define VM_DIRECTORY_COUNT_1G 512u
#define VM_PAGE_DIRECTORIES (AETHER_VM_DIRECT_MAP_LIMIT / UINT64_C(0x40000000))
#define VM_ENTRY_FLAGS (VM_PRESENT | VM_WRITABLE | VM_USER | VM_WRITE_THROUGH | \
                        VM_CACHE_DISABLE | VM_ACCESSED | VM_DIRTY | VM_GLOBAL | VM_NX)
#define VM_PTE_FLAGS (VM_PRESENT | VM_WRITABLE | VM_USER | VM_WRITE_THROUGH | \
                      VM_CACHE_DISABLE | VM_ACCESSED | VM_DIRTY | VM_GLOBAL | VM_NX)
#define VM_PARENT_FLAGS (VM_PRESENT | VM_WRITABLE)
#define VM_KERNEL_PML4_INDEX 256u
#define VM_KERNEL_REGION_MAX 16u

struct kernel_region_record {
    uint64_t reserved_base;
    uint64_t base;
    uint64_t end;
    uint64_t reserved_end;
    uint64_t flags;
    bool active;
};

static uint64_t pml4[VM_DIRECTORY_COUNT] __attribute__((aligned(4096)));
static uint64_t pdpt[VM_DIRECTORY_COUNT] __attribute__((aligned(4096)));
static uint64_t page_directories[VM_PAGE_DIRECTORIES][VM_DIRECTORY_COUNT]
    __attribute__((aligned(4096)));
static uint64_t kernel_region_pdpt[VM_DIRECTORY_COUNT] __attribute__((aligned(4096)));
static struct kernel_region_record kernel_regions[VM_KERNEL_REGION_MAX];
static struct { uint64_t physical, length; uintptr_t virtual_base; } mmio_maps[32];
static uint32_t mmio_map_count;
static uintptr_t mmio_next;
static struct aether_vm_kernel_layout kernel_layout;
static bool initialized;
static bool efi_runtime_ready;

static uint64_t *directory_entry(uint64_t virtual_address);
static uint64_t *table_pointer(uint64_t entry);
static bool split_large_page(uint64_t *directory_entry);
static bool get_page_table(uint64_t virtual_address, bool create,
                           uint64_t **table_out, uint32_t *entry_index);
static bool reclaim_empty_page_table(uint64_t *directory_entry);
static bool kernel_region_unmap(uint64_t virtual_address, uint64_t *physical_address);

static bool cpu_has_nx(void) {
    uint32_t maximum = 0;
    uint32_t eax = UINT32_C(0x80000000), ebx, ecx, edx;
    __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    maximum = eax;
    if (maximum < UINT32_C(0x80000001)) return false;
    eax = UINT32_C(0x80000001);
    __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    return (edx & (UINT32_C(1) << 20)) != 0;
}

static bool enable_nx(void) {
    if (!cpu_has_nx()) return false;
    uint32_t low, high;
    const uint32_t efer_msr = UINT32_C(0xc0000080);
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(efer_msr));
    low |= UINT32_C(1) << 11;
    __asm__ volatile("wrmsr" : : "a"(low), "d"(high), "c"(efer_msr) : "memory");
    __asm__ volatile("rdmsr" : "=a"(low), "=d"(high) : "c"(efer_msr));
    return (low & (UINT32_C(1) << 11)) != 0;
}

static uint64_t pte_permissions(uint64_t flags) {
    uint64_t result = flags & VM_WRITABLE;
    if ((flags & VM_EXECUTE_POLICY) == 0) result |= VM_NX;
    return result;
}

static bool protect_identity_range(uint64_t base, uint64_t end,
                                   uint64_t permissions) {
    if (base >= end || (base & (VM_PAGE_SIZE - 1u)) != 0 ||
        (end & (VM_PAGE_SIZE - 1u)) != 0 ||
        end > AETHER_VM_DIRECT_MAP_LIMIT) return false;
    bool changed = false;
    for (uint64_t address = base; address < end; address += VM_PAGE_SIZE) {
        uint64_t *pde = directory_entry(address);
        if (!pde || (*pde & VM_PRESENT) == 0) goto failed;
        if ((*pde & VM_LARGE) != 0 && !split_large_page(pde)) goto failed;
        uint64_t *table = table_pointer(*pde);
        if (!table) goto failed;
        uint32_t index = (uint32_t)((address >> 12) & 0x1ffu);
        uint64_t entry = table[index];
        if ((entry & VM_PRESENT) == 0 ||
            (entry & VM_ADDRESS_MASK) != address) goto failed;
        table[index] = address | VM_PRESENT | permissions;
        changed = true;
    }
    if (changed) aether_tlb_flush();
    return true;
failed:
    if (changed) aether_tlb_flush();
    return false;
}

static bool efi_runtime_permissions(uint32_t type, uint64_t attributes,
                                    uint64_t *permissions) {
    enum { EFI_RUNTIME_CODE = 5u, EFI_RUNTIME_DATA = 6u };
    const uint64_t cache_mask = UINT64_C(0x1f);
    const uint64_t read_protect = UINT64_C(1) << 13;
    const uint64_t write_protect = UINT64_C(1) << 12;
    const uint64_t execute_protect = UINT64_C(1) << 14;
    const uint64_t read_only = UINT64_C(1) << 17;
    uint64_t flags = 0;
    uint64_t cache = attributes & cache_mask;
    if (cache & (UINT64_C(0x1) | UINT64_C(0x2) | UINT64_C(0x10))) {
        /* UC is safe for WC too; the bootstrap PAT does not define WC. */
        flags |= VM_WRITE_THROUGH | VM_CACHE_DISABLE;
    } else if (cache & UINT64_C(0x4)) flags |= VM_WRITE_THROUGH;
    else if (!(cache & UINT64_C(0x8)) && cache != 0) return false;
    if (attributes & read_protect) return false;
    if (type == EFI_RUNTIME_DATA || (attributes & execute_protect)) flags |= VM_NX;
    if (type == EFI_RUNTIME_DATA && !(attributes & (write_protect | read_only)))
        flags |= VM_WRITABLE;
    *permissions = flags;
    return type == EFI_RUNTIME_CODE || type == EFI_RUNTIME_DATA;
}

static uint64_t *efi_runtime_directory_entry(uint64_t address, bool create) {
    if (address >= AETHER_VM_EFI_IDENTITY_LIMIT) return 0;
    uint32_t pdpt_index = (uint32_t)(address >> 30);
    uint64_t entry = pdpt[pdpt_index];
    if (!(entry & VM_PRESENT)) {
        if (!create) return 0;
        uint64_t directory_address = aether_page_alloc();
        if (!directory_address || directory_address >= AETHER_VM_DIRECT_MAP_LIMIT)
            return 0;
        uint64_t *directory = (uint64_t *)(uintptr_t)directory_address;
        for (uint32_t i = 0; i < VM_DIRECTORY_COUNT; ++i) directory[i] = 0;
        pdpt[pdpt_index] = directory_address | VM_PARENT_FLAGS;
        entry = pdpt[pdpt_index];
    }
    uint64_t *directory = table_pointer(entry);
    if (!directory) return 0;
    uint32_t index = (uint32_t)((address >> 21) & 0x1ffu);
    return &directory[index];
}

static bool efi_runtime_map_range(uint64_t base, uint64_t end,
                                  uint64_t permissions) {
    if (base >= end || (base & (VM_PAGE_SIZE - 1u)) ||
        (end & (VM_PAGE_SIZE - 1u)) || end > AETHER_VM_EFI_IDENTITY_LIMIT)
        return false;
    bool changed = false;
    for (uint64_t address = base; address < end; address += VM_PAGE_SIZE) {
        uint64_t *pde = efi_runtime_directory_entry(address, true);
        if (!pde) return false;
        if (!(*pde & VM_PRESENT)) {
            uint64_t table_address = aether_page_alloc();
            if (!table_address || table_address >= AETHER_VM_DIRECT_MAP_LIMIT)
                return false;
            uint64_t *new_table = (uint64_t *)(uintptr_t)table_address;
            for (uint32_t i = 0; i < VM_DIRECTORY_COUNT; ++i) new_table[i] = 0;
            *pde = table_address | VM_PARENT_FLAGS;
        }
        if ((*pde & VM_LARGE) && !split_large_page(pde)) return false;
        uint64_t *table = table_pointer(*pde);
        if (!table) return false;
        uint32_t index = (uint32_t)((address >> 12) & 0x1ffu);
        uint64_t pte = table[index];
        if ((pte & VM_PRESENT) && (pte & VM_ADDRESS_MASK) != address) return false;
        table[index] = address | VM_PRESENT | permissions;
        changed = true;
    }
    if (changed) aether_tlb_flush();
    return true;
}

/* Keep firmware Runtime Services identity-mapped with their UEFI code/data
   permissions. This loader does not call SetVirtualAddressMap. */
static bool prepare_efi_runtime(const struct aether_boot_info *boot_info) {
    enum { EFI_RUNTIME_CODE = 5u, EFI_RUNTIME_DATA = 6u };
    const uint64_t runtime_attribute = UINT64_C(1) << 63;
    if (!boot_info || boot_info->firmware_type != AETHER_FIRMWARE_UEFI ||
        !boot_info->efi_runtime_services || boot_info->memory_descriptor_size < 40u ||
        !boot_info->memory_map_address || !boot_info->memory_map_size ||
        boot_info->memory_map_size % boot_info->memory_descriptor_size) return false;
    const uint8_t *map = (const uint8_t *)(uintptr_t)boot_info->memory_map_address;
    bool found_code = false, found_data = false, table_in_data = false;
    for (uint64_t offset = 0; offset < boot_info->memory_map_size;
         offset += boot_info->memory_descriptor_size) {
        const uint32_t *type = (const uint32_t *)(const void *)(map + offset);
        if (*type != EFI_RUNTIME_CODE && *type != EFI_RUNTIME_DATA) continue;
        const uint64_t *fields = (const uint64_t *)(const void *)(map + offset + 8u);
        uint64_t base = fields[0], pages = fields[2], attributes = fields[3];
        if (!(attributes & runtime_attribute)) continue;
        uint64_t permissions;
        if (!efi_runtime_permissions(*type, attributes, &permissions)) return false;
        if (!pages || (base & (AETHER_VM_PAGE_SIZE - 1u)) ||
            pages > (UINT64_MAX - base) / AETHER_VM_PAGE_SIZE ||
            base >= AETHER_VM_EFI_IDENTITY_LIMIT ||
            pages * AETHER_VM_PAGE_SIZE > AETHER_VM_EFI_IDENTITY_LIMIT - base)
            return false;
        uint64_t end = base + pages * AETHER_VM_PAGE_SIZE;
        if (*type == EFI_RUNTIME_CODE) found_code = true;
        else {
            found_data = true;
            if (end - base >= 136u && boot_info->efi_runtime_services >= base &&
                boot_info->efi_runtime_services <= end - 136u)
                table_in_data = true;
        }
    }
    if (!found_code || !found_data || !table_in_data) return false;
    for (uint64_t offset = 0; offset < boot_info->memory_map_size;
         offset += boot_info->memory_descriptor_size) {
        const uint32_t *type = (const uint32_t *)(const void *)(map + offset);
        if (*type != EFI_RUNTIME_CODE && *type != EFI_RUNTIME_DATA) continue;
        const uint64_t *fields = (const uint64_t *)(const void *)(map + offset + 8u);
        uint64_t base = fields[0], pages = fields[2], attributes = fields[3];
        if (!(attributes & runtime_attribute)) continue;
        uint64_t permissions;
        if (!efi_runtime_permissions(*type, attributes, &permissions)) return false;
        if (!efi_runtime_map_range(base, base + pages * AETHER_VM_PAGE_SIZE,
                                   permissions)) return false;
    }
    return true;
}

bool aether_vm_efi_runtime_ready(void) {
    return initialized && efi_runtime_ready;
}

bool aether_vm_efi_runtime_translate(uint64_t virtual_address,
                                     uint64_t *physical_address,
                                     uint64_t *flags) {
    if (!initialized || !efi_runtime_ready ||
        virtual_address >= AETHER_VM_EFI_IDENTITY_LIMIT) return false;
    uint64_t pdpt_entry = pdpt[virtual_address >> 30];
    if (!(pdpt_entry & VM_PRESENT)) return false;
    uint64_t *directory = table_pointer(pdpt_entry);
    if (!directory) return false;
    uint64_t pde = directory[(virtual_address >> 21) & 0x1ffu];
    if (!(pde & VM_PRESENT)) return false;
    if (pde & VM_LARGE) {
        if (physical_address)
            *physical_address = (pde & VM_LARGE_ADDRESS_MASK) +
                                (virtual_address & (VM_LARGE_PAGE_SIZE - 1u));
        if (flags) *flags = pde & VM_ENTRY_FLAGS;
        return true;
    }
    uint64_t *table = table_pointer(pde);
    if (!table) return false;
    uint64_t pte = table[(virtual_address >> 12) & 0x1ffu];
    if (!(pte & VM_PRESENT)) return false;
    if (physical_address)
        *physical_address = (pte & VM_ADDRESS_MASK) |
                            (virtual_address & (VM_PAGE_SIZE - 1u));
    if (flags) *flags = pte & VM_ENTRY_FLAGS;
    return true;
}

static bool efi_runtime_high_identity_selftest(void) {
    if (!efi_runtime_ready) return true;
    uint32_t pdpt_index = 4u;
    while (pdpt_index < VM_DIRECTORY_COUNT && (pdpt[pdpt_index] & VM_PRESENT))
        ++pdpt_index;
    if (pdpt_index == VM_DIRECTORY_COUNT) return true;

    uint64_t address = ((uint64_t)pdpt_index << 30) + VM_PAGE_SIZE;
    if (!efi_runtime_map_range(address, address + VM_PAGE_SIZE,
                               VM_WRITABLE | VM_NX)) return false;
    uint64_t physical = 0, flags = 0;
    bool valid = aether_vm_efi_runtime_translate(address, &physical, &flags) &&
                 physical == address && (flags & (VM_WRITABLE | VM_NX)) ==
                     (VM_WRITABLE | VM_NX);

    uint64_t *directory = table_pointer(pdpt[pdpt_index]);
    uint32_t directory_index = (uint32_t)((address >> 21) & 0x1ffu);
    if (!directory || (directory[directory_index] & VM_LARGE)) return false;
    uint64_t page_table = directory[directory_index] & VM_ADDRESS_MASK;
    uint64_t page_directory = pdpt[pdpt_index] & VM_ADDRESS_MASK;
    pdpt[pdpt_index] = 0;
    __asm__ volatile("mfence" : : : "memory");
    aether_tlb_flush();
    if (!aether_page_free(page_table)) valid = false;
    if (!aether_page_free(page_directory)) valid = false;
    return valid;
}

static uint64_t *directory_entry(uint64_t virtual_address) {
    uint64_t index = virtual_address / VM_LARGE_PAGE_SIZE;
    uint64_t directory = index / VM_DIRECTORY_COUNT_1G;
    uint64_t entry = index % VM_DIRECTORY_COUNT_1G;
    if (directory >= VM_PAGE_DIRECTORIES) return 0;
    return &page_directories[directory][entry];
}

static bool range_is_direct_mapped(uint64_t base, uint64_t length) {
    return length != 0 && base < AETHER_VM_DIRECT_MAP_LIMIT &&
           length <= AETHER_VM_DIRECT_MAP_LIMIT - base;
}

static inline void invalidate_page(uint64_t address) {
    __asm__ volatile("invlpg (%0)" : : "r"((uintptr_t)address) : "memory");
}

static void zero_page(uint64_t *page) {
    for (uint32_t i = 0; i < VM_DIRECTORY_COUNT; ++i) page[i] = 0;
}

static uint64_t *table_pointer(uint64_t entry) {
    uint64_t address = entry & VM_ADDRESS_MASK;
    if (address >= AETHER_VM_DIRECT_MAP_LIMIT) return 0;
    return (uint64_t *)(uintptr_t)address;
}

static bool split_large_page(uint64_t *directory_entry) {
    uint64_t old = *directory_entry;
    if ((old & (VM_PRESENT | VM_LARGE)) != (VM_PRESENT | VM_LARGE)) return false;

    uint64_t table_address = aether_page_alloc();
    if (table_address == 0 || table_address >= AETHER_VM_DIRECT_MAP_LIMIT) return false;
    uint64_t *table = (uint64_t *)(uintptr_t)table_address;
    zero_page(table);

    uint64_t physical_base = old & VM_LARGE_ADDRESS_MASK;
    uint64_t flags = old & VM_PTE_FLAGS;
    for (uint32_t i = 0; i < VM_DIRECTORY_COUNT; ++i)
        table[i] = (physical_base + (uint64_t)i * VM_PAGE_SIZE) | flags;

    *directory_entry = table_address | VM_PARENT_FLAGS;
    __asm__ volatile("mfence" : : : "memory");
    return true;
}

static bool get_page_table(uint64_t virtual_address, bool create,
                           uint64_t **table_out, uint32_t *entry_index) {
    if (!initialized || virtual_address >= AETHER_VM_DIRECT_MAP_LIMIT) return false;
    uint64_t *pde = directory_entry(virtual_address);
    if (!pde) return false;
    if ((*pde & VM_LARGE) != 0) {
        if (!create || !split_large_page(pde)) return false;
    }
    if ((*pde & VM_PRESENT) == 0) {
        if (!create) return false;
        uint64_t table_address = aether_page_alloc();
        if (table_address == 0 || table_address >= AETHER_VM_DIRECT_MAP_LIMIT) return false;
        zero_page((uint64_t *)(uintptr_t)table_address);
        *pde = table_address | VM_PARENT_FLAGS;
    }
    uint64_t *table = table_pointer(*pde);
    if (!table) return false;
    *table_out = table;
    *entry_index = (uint32_t)((virtual_address >> 12) & 0x1ffu);
    return true;
}

static bool coalesce_page_table(uint32_t directory_index) {
    uint64_t *pde = directory_entry((uint64_t)directory_index * VM_LARGE_PAGE_SIZE);
    if (!pde) return false;
    uint64_t old_directory_entry = *pde;
    if ((old_directory_entry & VM_PRESENT) == 0 ||
        (old_directory_entry & VM_LARGE) != 0)
        return false;
    uint64_t table_address = old_directory_entry & VM_ADDRESS_MASK;
    uint64_t *table = table_pointer(old_directory_entry);
    if (!table) return false;

    uint64_t first = table[0];
    if ((first & VM_PRESENT) == 0) return false;
    uint64_t physical_base = first & VM_ADDRESS_MASK;
    uint64_t common_flags = first & VM_PTE_FLAGS;
    if ((physical_base & (VM_LARGE_PAGE_SIZE - 1u)) != 0) return false;
    for (uint32_t i = 1; i < VM_DIRECTORY_COUNT; ++i) {
        uint64_t entry = table[i];
        if ((entry & VM_PRESENT) == 0 ||
            (entry & VM_ADDRESS_MASK) != physical_base + (uint64_t)i * VM_PAGE_SIZE ||
            (entry & VM_PTE_FLAGS) != common_flags)
            return false;
    }

    *pde = physical_base | common_flags | VM_LARGE;
    __asm__ volatile("mfence" : : : "memory");
    aether_tlb_flush();
    if (!aether_page_free(table_address)) {
        *pde = old_directory_entry;
        __asm__ volatile("mfence" : : : "memory");
        return false;
    }
    return true;
}

static bool reclaim_empty_page_table(uint64_t *directory_entry) {
    uint64_t old = *directory_entry;
    if ((old & VM_PRESENT) == 0 || (old & VM_LARGE) != 0) return false;
    uint64_t *table = table_pointer(old);
    if (!table) return false;
    for (uint32_t i = 0; i < VM_DIRECTORY_COUNT; ++i) {
        if ((table[i] & VM_PRESENT) != 0) return false;
    }

    *directory_entry = 0;
    __asm__ volatile("mfence" : : : "memory");
    aether_tlb_flush();
    if (!aether_page_free(old & VM_ADDRESS_MASK)) {
        *directory_entry = old;
        __asm__ volatile("mfence" : : : "memory");
        return false;
    }
    return true;
}

bool aether_vm_init(const struct aether_boot_info *boot_info,
                    uint64_t kernel_start, uint64_t kernel_size,
                    const struct aether_vm_kernel_layout *layout) {
    initialized = false;
    efi_runtime_ready = false;
    uint64_t stack_pointer;
    __asm__ volatile("mov %%rsp, %0" : "=r"(stack_pointer));
    uint64_t cr4;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    if (!boot_info || !layout ||
        boot_info->magic != AETHER_BOOT_INFO_MAGIC ||
        boot_info->version != AETHER_BOOT_INFO_VERSION ||
        boot_info->size < sizeof(*boot_info) ||
        boot_info->kernel_address != kernel_start ||
        boot_info->kernel_memory_size != kernel_size) return false;
    if (!cpu_has_nx()) return false;
    if (
        !range_is_direct_mapped(kernel_start, kernel_size) ||
        !range_is_direct_mapped((uintptr_t)boot_info, sizeof(*boot_info)) ||
        !range_is_direct_mapped(boot_info->memory_map_address,
                                boot_info->memory_map_size) ||
        !range_is_direct_mapped((uintptr_t)pml4, sizeof(pml4)) ||
        !range_is_direct_mapped((uintptr_t)pdpt, sizeof(pdpt)) ||
        !range_is_direct_mapped((uintptr_t)page_directories, sizeof(page_directories)) ||
        !range_is_direct_mapped((uintptr_t)kernel_region_pdpt,
                                sizeof(kernel_region_pdpt)) ||
        (cr4 & VM_CR4_LA57) != 0) return false;
    if (stack_pointer < kernel_start || stack_pointer > kernel_start + kernel_size ||
        layout->text_start != kernel_start ||
        layout->text_start >= layout->text_end ||
        layout->text_end != layout->rodata_start ||
        layout->rodata_start >= layout->rodata_end ||
        layout->rodata_end != layout->data_start ||
        layout->data_start >= layout->data_end ||
        layout->data_end != kernel_start + kernel_size ||
        ((layout->text_start | layout->text_end | layout->rodata_start |
          layout->rodata_end | layout->data_start | layout->data_end) &
         (VM_PAGE_SIZE - 1u)) != 0 ||
        stack_pointer < layout->data_start || stack_pointer >= layout->data_end)
        return false;

    if (!enable_nx()) return false;
    kernel_layout = *layout;

    /* The bootstrap page tables are replaced by kernel-owned 2 MiB identity maps. */
    zero_page(pml4);
    zero_page(pdpt);
    zero_page(kernel_region_pdpt);
    mmio_map_count = 0;
    mmio_next = AETHER_VM_MMIO_BASE;
    for (uint32_t i = 0; i < VM_KERNEL_REGION_MAX; ++i)
        kernel_regions[i] = (struct kernel_region_record){0};
    for (uint64_t i = 0; i < VM_PAGE_DIRECTORIES; ++i)
        zero_page(page_directories[i]);
    pml4[0] = (uintptr_t)pdpt | VM_PARENT_FLAGS;
    for (uint64_t directory = 0; directory < VM_PAGE_DIRECTORIES; ++directory) {
        pdpt[directory] = (uintptr_t)page_directories[directory] | VM_PARENT_FLAGS;
        for (uint32_t i = 0; i < VM_DIRECTORY_COUNT; ++i) {
            uint64_t physical = (directory * UINT64_C(0x40000000)) +
                                (uint64_t)i * VM_LARGE_PAGE_SIZE;
            page_directories[directory][i] = physical |
                VM_PRESENT | VM_WRITABLE | VM_LARGE | VM_NX;
        }
    }
    pml4[VM_KERNEL_PML4_INDEX] =
        (uintptr_t)kernel_region_pdpt | VM_PARENT_FLAGS;

    initialized = true;
    efi_runtime_ready = prepare_efi_runtime(boot_info);
    if (!protect_identity_range(layout->text_start, layout->text_end, 0) ||
        !protect_identity_range(layout->rodata_start, layout->rodata_end, VM_NX) ||
        !protect_identity_range(layout->data_start, layout->data_end,
                                VM_WRITABLE | VM_NX)) {
        initialized = false;
        return false;
    }
    __asm__ volatile("mov %0, %%cr3" : : "r"((uintptr_t)pml4) : "memory");
    /* The shootdown protocol reloads CR3. Disable global translations and
       PCIDs so a reload invalidates every translation used by AETHER. The
       new CR3 has a zero PCID before clearing PCIDE. */
    cr4 &= ~(VM_CR4_PGE | VM_CR4_PCIDE);
    __asm__ volatile("mov %0, %%cr4" : : "r"(cr4) : "memory");
    uintptr_t cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= (uintptr_t)1u << 16; /* Enforce read-only supervisor mappings. */
    __asm__ volatile("mov %0, %%cr0" : : "r"(cr0) : "memory");
    return true;
}

bool aether_vm_translate(uint64_t virtual_address, uint64_t *physical_address,
                         uint64_t *flags) {
    if (!initialized || virtual_address >= AETHER_VM_DIRECT_MAP_LIMIT) return false;
    uint64_t *pde_pointer = directory_entry(virtual_address);
    if (!pde_pointer) return false;
    uint64_t pde = *pde_pointer;
    if ((pde & VM_PRESENT) == 0) return false;
    if ((pde & VM_LARGE) != 0) {
        if (physical_address)
            *physical_address = (pde & VM_LARGE_ADDRESS_MASK) +
                                (virtual_address & (VM_LARGE_PAGE_SIZE - 1u));
        if (flags) *flags = pde & VM_ENTRY_FLAGS;
        return true;
    }
    uint64_t *table = table_pointer(pde);
    if (!table) return false;
    uint64_t pte = table[(uint32_t)((virtual_address >> 12) & 0x1ffu)];
    if ((pte & VM_PRESENT) == 0) return false;
    if (physical_address)
        *physical_address = (pte & VM_ADDRESS_MASK) | (virtual_address & 0xfffu);
    if (flags) *flags = pte & VM_ENTRY_FLAGS;
    return true;
}

bool aether_vm_space_create(struct aether_vm_space *space) {
    if (!initialized || !space) return false;
    space->root_physical = 0;
    space->pdpt_physical = 0;
    space->region_count = 0;
    uint64_t root_address = aether_page_alloc();
    if (root_address == 0) return false;
    uint64_t pdpt_address = aether_page_alloc();
    if (pdpt_address == 0) {
        (void)aether_page_free(root_address);
        return false;
    }

    uint64_t *root = (uint64_t *)(uintptr_t)root_address;
    uint64_t *space_pdpt = (uint64_t *)(uintptr_t)pdpt_address;
    for (uint32_t i = 0; i < VM_DIRECTORY_COUNT; ++i) {
        root[i] = 0;
        space_pdpt[i] = 0;
    }
    for (uint32_t i = 0; i < VM_PAGE_DIRECTORIES; ++i)
        space_pdpt[i] = pdpt[i]; /* Shared supervisor-only kernel identity map. */
    root[0] = pdpt_address | VM_PRESENT | VM_WRITABLE | VM_USER;
    root[VM_KERNEL_PML4_INDEX] = pml4[VM_KERNEL_PML4_INDEX];
    space->root_physical = root_address;
    space->pdpt_physical = pdpt_address;
    return true;
}

static bool kernel_region_lookup(uint64_t virtual_address, bool create,
                                 uint64_t **table_out, uint32_t *index_out) {
    if (virtual_address < AETHER_VM_KERNEL_REGION_BASE ||
        virtual_address >= AETHER_VM_MMIO_LIMIT) return false;
    uint32_t pdpt_index = (uint32_t)((virtual_address >> 30) & 0x1ffu);
    uint32_t pd_index = (uint32_t)((virtual_address >> 21) & 0x1ffu);
    uint32_t pt_index = (uint32_t)((virtual_address >> 12) & 0x1ffu);
    uint64_t entry = kernel_region_pdpt[pdpt_index];
    if ((entry & VM_PRESENT) == 0) {
        if (!create) return false;
        uint64_t pd_address = aether_page_alloc();
        if (pd_address == 0) return false;
        zero_page((uint64_t *)(uintptr_t)pd_address);
        kernel_region_pdpt[pdpt_index] = pd_address | VM_PARENT_FLAGS;
        entry = kernel_region_pdpt[pdpt_index];
    }
    uint64_t *pd = table_pointer(entry);
    if (!pd) return false;
    entry = pd[pd_index];
    if ((entry & VM_PRESENT) == 0) {
        if (!create) return false;
        uint64_t pt_address = aether_page_alloc();
        if (pt_address == 0) return false;
        zero_page((uint64_t *)(uintptr_t)pt_address);
        pd[pd_index] = pt_address | VM_PARENT_FLAGS;
        entry = pd[pd_index];
    }
    uint64_t *pt = table_pointer(entry);
    if (!pt) return false;
    *table_out = pt;
    *index_out = pt_index;
    return true;
}

bool aether_vm_kernel_region_translate(uintptr_t virtual_address,
                                       uint64_t *physical_address,
                                       uint64_t *flags) {
    uint64_t *table;
    uint32_t index;
    if (virtual_address >= AETHER_VM_KERNEL_REGION_LIMIT || !initialized ||
        !kernel_region_lookup(virtual_address, false,
                                               &table, &index)) return false;
    uint64_t entry = table[index];
    if ((entry & VM_PRESENT) == 0) return false;
    if (physical_address)
        *physical_address = (entry & VM_ADDRESS_MASK) |
                           ((uint64_t)virtual_address & 0xfffu);
    if (flags) *flags = entry & VM_ENTRY_FLAGS;
    return true;
}

static bool kernel_region_unmap(uint64_t virtual_address,
                                uint64_t *physical_address) {
    uint32_t pdpt_index = (uint32_t)((virtual_address >> 30) & 0x1ffu);
    uint32_t pd_index = (uint32_t)((virtual_address >> 21) & 0x1ffu);
    uint64_t *pd = table_pointer(kernel_region_pdpt[pdpt_index]);
    if (!pd) return false;
    uint64_t pd_entry = pd[pd_index];
    uint64_t *pt = table_pointer(pd_entry);
    if (!pt) return false;
    uint32_t pt_index = (uint32_t)((virtual_address >> 12) & 0x1ffu);
    uint64_t old = pt[pt_index];
    if ((old & VM_PRESENT) == 0) return false;
    pt[pt_index] = 0;
    if (physical_address) *physical_address = old & VM_ADDRESS_MASK;
    invalidate_page(virtual_address);
    aether_tlb_flush();
    if (reclaim_empty_page_table(&pd[pd_index])) {
        bool empty = true;
        for (uint32_t i = 0; i < VM_DIRECTORY_COUNT; ++i)
            if ((pd[i] & VM_PRESENT) != 0) empty = false;
        if (empty) {
            uint64_t old_pd = kernel_region_pdpt[pdpt_index];
            kernel_region_pdpt[pdpt_index] = 0;
            __asm__ volatile("mfence" : : : "memory");
            aether_tlb_flush();
            (void)aether_page_free(old_pd & VM_ADDRESS_MASK);
        }
    }
    return true;
}

bool aether_vm_kernel_region_create(uint64_t page_count, uint64_t flags,
                                    uintptr_t *base_out) {
    if (!initialized || !base_out || page_count == 0 ||
        (flags & ~VM_WRITABLE) != 0 ||
        page_count > (AETHER_VM_KERNEL_REGION_LIMIT -
                      AETHER_VM_KERNEL_REGION_BASE) / VM_PAGE_SIZE)
        return false;
    uint32_t slot = VM_KERNEL_REGION_MAX;
    for (uint32_t i = 0; i < VM_KERNEL_REGION_MAX; ++i)
        if (!kernel_regions[i].active) { slot = i; break; }
    if (slot == VM_KERNEL_REGION_MAX) return false;
    uint64_t span = (page_count + 2u) * VM_PAGE_SIZE;
    uint64_t reserved = AETHER_VM_KERNEL_REGION_BASE;
    for (;;) {
        bool moved = false;
        for (uint32_t i = 0; i < VM_KERNEL_REGION_MAX; ++i) {
            if (!kernel_regions[i].active) continue;
            const struct kernel_region_record *r = &kernel_regions[i];
            if (reserved < r->reserved_end && r->reserved_base < reserved + span) {
                reserved = r->reserved_end;
                moved = true;
                break;
            }
        }
        if (!moved) break;
        if (reserved > AETHER_VM_KERNEL_REGION_LIMIT - span) return false;
    }
    if (reserved > AETHER_VM_KERNEL_REGION_LIMIT - span) return false;
    uint64_t base = reserved + VM_PAGE_SIZE;
    uint64_t end = base + page_count * VM_PAGE_SIZE;
    struct kernel_region_record record = {
        .reserved_base = reserved, .base = base, .end = end,
        .reserved_end = end + VM_PAGE_SIZE, .flags = flags, .active = true
    };
    kernel_regions[slot] = record;
    uint64_t mapped = 0;
    for (; mapped < page_count; ++mapped) {
        uint64_t physical = aether_page_alloc();
        uint64_t *table;
        uint32_t index;
        if (physical == 0 || !kernel_region_lookup(base + mapped * VM_PAGE_SIZE,
                                                    true, &table, &index) ||
            (table[index] & VM_PRESENT) != 0) {
            if (physical != 0) (void)aether_page_free(physical);
            break;
        }
        table[index] = physical | VM_PRESENT | pte_permissions(flags);
        if ((flags & VM_WRITABLE) == 0 &&
            !protect_identity_range(physical, physical + VM_PAGE_SIZE, VM_NX)) {
            table[index] = 0;
            (void)aether_page_free(physical);
            break;
        }
        invalidate_page(base + mapped * VM_PAGE_SIZE);
    }
    if (mapped != page_count) {
        while (mapped != 0) {
            uint64_t physical = 0;
            --mapped;
            (void)kernel_region_unmap(base + mapped * VM_PAGE_SIZE, &physical);
            if ((flags & VM_WRITABLE) == 0)
                (void)protect_identity_range(physical, physical + VM_PAGE_SIZE,
                                             VM_WRITABLE | VM_NX);
            (void)aether_page_free(physical);
        }
        kernel_regions[slot] = (struct kernel_region_record){0};
        return false;
    }
    *base_out = (uintptr_t)base;
    return true;
}

bool aether_vm_kernel_region_destroy(uintptr_t base) {
    uint32_t slot = 0;
    while (slot < VM_KERNEL_REGION_MAX &&
           (!kernel_regions[slot].active || kernel_regions[slot].base != base))
        ++slot;
    if (slot == VM_KERNEL_REGION_MAX) return false;
    struct kernel_region_record record = kernel_regions[slot];
    for (uint64_t address = record.base; address < record.end;
         address += VM_PAGE_SIZE) {
        uint64_t physical = 0;
        if (!kernel_region_unmap(address, &physical)) return false;
        if ((record.flags & VM_WRITABLE) == 0 &&
            !protect_identity_range(physical, physical + VM_PAGE_SIZE,
                                    VM_WRITABLE | VM_NX)) return false;
        if (!aether_page_free(physical)) return false;
    }
    kernel_regions[slot] = (struct kernel_region_record){0};
    return true;
}

#if AETHER_TEST_TLB == 1
bool aether_vm_test_replace_kernel_page(uintptr_t base, uint64_t physical) {
    if ((physical & (VM_PAGE_SIZE - 1u)) || physical >= AETHER_VM_DIRECT_MAP_LIMIT)
        return false;
    for (uint32_t i = 0; i < VM_KERNEL_REGION_MAX; ++i) {
        struct kernel_region_record *r = &kernel_regions[i];
        if (!r->active || r->base != base || r->end != base + VM_PAGE_SIZE ||
            r->flags != VM_WRITABLE) continue;
        uint64_t *table;
        uint32_t index;
        if (!kernel_region_lookup(base, false, &table, &index) ||
            !(table[index] & VM_PRESENT)) return false;
        table[index] = physical | (table[index] & VM_PTE_FLAGS);
        __asm__ volatile("mfence" : : : "memory");
        invalidate_page(base);
        aether_tlb_flush();
        return true;
    }
    return false;
}
#endif

bool aether_vm_kernel_region_selftest(void) {
    uintptr_t rw_base = 0, ro_base = 0;
    uint64_t physical = 0, flags = 0;
    bool valid = aether_vm_translate(kernel_layout.text_start, &physical, &flags) &&
                 (flags & VM_WRITABLE) == 0 && (flags & VM_NX) == 0 &&
                 aether_vm_translate(kernel_layout.rodata_start, &physical, &flags) &&
                 (flags & VM_WRITABLE) == 0 && (flags & VM_NX) != 0 &&
                 aether_vm_translate(kernel_layout.data_start, &physical, &flags) &&
                 (flags & VM_WRITABLE) != 0 && (flags & VM_NX) != 0;
    valid = aether_vm_kernel_region_create(2, VM_WRITABLE, &rw_base) && valid;
    if (!valid) return false;
    volatile uint64_t *words = (volatile uint64_t *)rw_base;
    words[0] = UINT64_C(0xa37e4a4554484552);
    words[512] = UINT64_C(0x4b45524e454c4e58);
    valid = words[0] == UINT64_C(0xa37e4a4554484552) &&
            words[512] == UINT64_C(0x4b45524e454c4e58) &&
            aether_vm_kernel_region_translate(rw_base, &physical, &flags) &&
            (flags & VM_WRITABLE) != 0 && (flags & VM_NX) != 0;
    valid = !aether_vm_kernel_region_translate(rw_base - VM_PAGE_SIZE,
                                                &physical, &flags) && valid;
    valid = !aether_vm_kernel_region_translate(rw_base + 2u * VM_PAGE_SIZE,
                                                &physical, &flags) && valid;
    struct aether_vm_space space = {0};
    if (valid) valid = aether_vm_space_create(&space);
    if (valid) valid = aether_vm_space_activate(&space);
    if (valid) valid = words[0] == UINT64_C(0xa37e4a4554484552);
    aether_vm_activate_kernel();
    if (space.root_physical != 0)
        valid = aether_vm_space_destroy(&space) && valid;
    valid = aether_vm_kernel_region_destroy(rw_base) && valid;
    valid = !aether_vm_kernel_region_translate(rw_base, &physical, &flags) && valid;
    valid = aether_vm_kernel_region_create(1, 0, &ro_base) && valid;
    if (ro_base != 0) {
        valid = aether_vm_kernel_region_translate(ro_base, &physical, &flags) &&
                (flags & VM_WRITABLE) == 0 && (flags & VM_NX) != 0 && valid;
        valid = aether_vm_translate(physical, 0, &flags) &&
                (flags & VM_WRITABLE) == 0 && (flags & VM_NX) != 0 && valid;
        valid = aether_vm_kernel_region_destroy(ro_base) && valid;
        valid = aether_vm_translate(physical, 0, &flags) &&
                (flags & VM_WRITABLE) != 0 && valid;
    }
    return valid;
}

bool aether_vm_space_region_add(struct aether_vm_space *space,
                                uint64_t base, uint64_t page_count,
                                uint64_t flags, uint32_t guard_before_pages,
                                uint32_t guard_after_pages) {
    if (!initialized || !space || space->root_physical == 0 ||
        space->pdpt_physical == 0 ||
        space->region_count >= AETHER_VM_REGION_MAX || page_count == 0 ||
        (base & (VM_PAGE_SIZE - 1u)) != 0 ||
        (flags & ~(VM_WRITABLE | VM_EXECUTE_POLICY)) != 0 ||
        (flags & (VM_WRITABLE | VM_EXECUTE_POLICY)) ==
            (VM_WRITABLE | VM_EXECUTE_POLICY) ||
        base < AETHER_VM_USER_BASE ||
        base >= AETHER_VM_USER_LIMIT ||
        page_count > (AETHER_VM_USER_LIMIT - base) / VM_PAGE_SIZE)
        return false;

    uint64_t before_size = (uint64_t)guard_before_pages * VM_PAGE_SIZE;
    uint64_t after_size = (uint64_t)guard_after_pages * VM_PAGE_SIZE;
    uint64_t end = base + page_count * VM_PAGE_SIZE;
    if (before_size > base - AETHER_VM_USER_BASE ||
        after_size > AETHER_VM_USER_LIMIT - end) return false;
    struct aether_vm_region region = {
        .reserved_base = base - before_size,
        .base = base,
        .end = end,
        .reserved_end = end + after_size,
        .flags = flags,
    };
    for (uint32_t i = 0; i < space->region_count; ++i) {
        const struct aether_vm_region *existing = &space->regions[i];
        if (region.reserved_base < existing->reserved_end &&
            existing->reserved_base < region.reserved_end) return false;
    }
    space->regions[space->region_count++] = region;
    return true;
}

static const struct aether_vm_region *find_user_region(
    const struct aether_vm_space *space, uint64_t virtual_address) {
    if (!space || space->region_count > AETHER_VM_REGION_MAX) return 0;
    for (uint32_t i = 0; i < space->region_count; ++i) {
        const struct aether_vm_region *region = &space->regions[i];
        if (virtual_address >= region->base &&
            virtual_address < region->end) return region;
    }
    return 0;
}

bool aether_vm_space_region_remove(struct aether_vm_space *space,
                                  uint64_t base) {
    if (!initialized || !space || space->root_physical == 0 ||
        space->pdpt_physical == 0 ||
        space->region_count > AETHER_VM_REGION_MAX) return false;
    uint32_t index = 0;
    while (index < space->region_count && space->regions[index].base != base)
        ++index;
    if (index == space->region_count) return false;

    struct aether_vm_region region = space->regions[index];
    uint64_t *space_pdpt = (uint64_t *)(uintptr_t)space->pdpt_physical;
    for (uint64_t address = region.base; address < region.end;) {
        uint32_t pdpt_index = (uint32_t)((address >> 30) & 0x1ffu);
        uint64_t pdpt_entry = space_pdpt[pdpt_index];
        if ((pdpt_entry & (VM_PRESENT | VM_USER)) !=
            (VM_PRESENT | VM_USER)) {
            address = (address & ~UINT64_C(0x3fffffff)) +
                      UINT64_C(0x40000000);
            continue;
        }
        uint64_t *pd = table_pointer(pdpt_entry);
        if (!pd) return false;
        uint32_t pde_index = (uint32_t)((address >> 21) & 0x1ffu);
        uint64_t pde = pd[pde_index];
        if ((pde & (VM_PRESENT | VM_USER | VM_LARGE)) !=
            (VM_PRESENT | VM_USER)) {
            address = (address & ~UINT64_C(0x1fffff)) +
                      UINT64_C(0x200000);
            continue;
        }
        uint64_t *pt = table_pointer(pde);
        if (!pt) return false;
        uint32_t pte_index = (uint32_t)((address >> 12) & 0x1ffu);
        if ((pt[pte_index] & (VM_PRESENT | VM_USER)) ==
            (VM_PRESENT | VM_USER) &&
            !aether_vm_space_unmap_page(space, address)) return false;
        address += VM_PAGE_SIZE;
    }
    for (uint32_t i = index + 1; i < space->region_count; ++i)
        space->regions[i - 1] = space->regions[i];
    --space->region_count;
    return true;
}

bool aether_vm_space_translate(const struct aether_vm_space *space,
                               uint64_t virtual_address,
                               uint64_t *physical_address, uint64_t *flags) {
    if (!initialized || !space || space->root_physical == 0 ||
        space->pdpt_physical == 0 || virtual_address >= AETHER_VM_USER_LIMIT)
        return false;
    const uint64_t *root = (const uint64_t *)(uintptr_t)space->root_physical;
    if ((root[0] & VM_PRESENT) == 0) return false;
    const uint64_t *space_pdpt = (const uint64_t *)(uintptr_t)space->pdpt_physical;
    uint32_t pdpt_index = (uint32_t)((virtual_address >> 30) & 0x1ffu);
    uint64_t pdpt_entry = space_pdpt[pdpt_index];
    if ((pdpt_entry & VM_PRESENT) == 0) return false;
    if ((pdpt_entry & VM_USER) == 0) {
        if (virtual_address >= AETHER_VM_USER_BASE) return false;
        return aether_vm_translate(virtual_address, physical_address, flags);
    }
    uint64_t *pd = table_pointer(pdpt_entry);
    if (!pd) return false;
    uint32_t pde_index = (uint32_t)((virtual_address >> 21) & 0x1ffu);
    uint64_t pde = pd[pde_index];
    if ((pde & (VM_PRESENT | VM_USER)) != (VM_PRESENT | VM_USER)) return false;
    if ((pde & VM_LARGE) != 0) {
        if (physical_address)
            *physical_address = (pde & VM_LARGE_ADDRESS_MASK) +
                                (virtual_address & (VM_LARGE_PAGE_SIZE - 1u));
        if (flags) *flags = pde & VM_ENTRY_FLAGS;
        return true;
    }
    uint64_t *pt = table_pointer(pde);
    if (!pt) return false;
    uint64_t pte = pt[(uint32_t)((virtual_address >> 12) & 0x1ffu)];
    if ((pte & (VM_PRESENT | VM_USER)) != (VM_PRESENT | VM_USER)) return false;
    if (physical_address)
        *physical_address = (pte & VM_ADDRESS_MASK) | (virtual_address & 0xfffu);
    if (flags) *flags = pte & VM_ENTRY_FLAGS;
    return true;
}

bool aether_vm_space_map_page(struct aether_vm_space *space,
                              uint64_t virtual_address,
                              uint64_t physical_address, uint64_t flags) {
    const struct aether_vm_region *region =
        space ? find_user_region(space, virtual_address) : 0;
    if (!initialized || !space || space->root_physical == 0 ||
        space->pdpt_physical == 0 ||
        (virtual_address & (VM_PAGE_SIZE - 1u)) != 0 ||
        (physical_address & (VM_PAGE_SIZE - 1u)) != 0 ||
        virtual_address < AETHER_VM_USER_BASE ||
        virtual_address >= AETHER_VM_USER_LIMIT ||
        physical_address >= AETHER_VM_DIRECT_MAP_LIMIT ||
        (flags & ~(VM_WRITABLE | VM_EXECUTE_POLICY)) != 0 ||
        (flags & (VM_WRITABLE | VM_EXECUTE_POLICY)) ==
            (VM_WRITABLE | VM_EXECUTE_POLICY) ||
        !region || flags != region->flags ||
        aether_vm_space_translate(space, virtual_address, 0, 0))
        return false;

    uint64_t *space_pdpt = (uint64_t *)(uintptr_t)space->pdpt_physical;
    uint32_t pdpt_index = (uint32_t)((virtual_address >> 30) & 0x1ffu);
    uint32_t pde_index = (uint32_t)((virtual_address >> 21) & 0x1ffu);
    uint32_t pte_index = (uint32_t)((virtual_address >> 12) & 0x1ffu);
    uint64_t pdpt_entry = space_pdpt[pdpt_index];
    bool made_pd = false;
    bool made_pt = false;
    uint64_t pd_address = 0;
    uint64_t pt_address = 0;
    if ((pdpt_entry & VM_PRESENT) == 0) {
        pd_address = aether_page_alloc();
        if (pd_address == 0) return false;
        zero_page((uint64_t *)(uintptr_t)pd_address);
        space_pdpt[pdpt_index] = pd_address | VM_PRESENT | VM_WRITABLE | VM_USER;
        pdpt_entry = space_pdpt[pdpt_index];
        made_pd = true;
    } else if ((pdpt_entry & VM_USER) == 0) {
        return false;
    }
    uint64_t *pd = table_pointer(pdpt_entry);
    if (!pd) return false;
    uint64_t pde = pd[pde_index];
    if ((pde & VM_PRESENT) == 0) {
        pt_address = aether_page_alloc();
        if (pt_address == 0) goto rollback;
        zero_page((uint64_t *)(uintptr_t)pt_address);
        pd[pde_index] = pt_address | VM_PRESENT | VM_WRITABLE | VM_USER;
        pde = pd[pde_index];
        made_pt = true;
    } else if ((pde & (VM_USER | VM_LARGE)) != VM_USER) {
        goto rollback;
    }
    uint64_t *pt = table_pointer(pde);
    if (!pt || (pt[pte_index] & VM_PRESENT) != 0) goto rollback;
    pt[pte_index] = physical_address | VM_PRESENT | VM_USER |
                    pte_permissions(flags);
    __asm__ volatile("mfence" : : : "memory");
    if (aether_tlb_root_in_use(space->root_physical)) aether_tlb_flush();
    return true;

rollback:
    if (made_pt) {
        pd[pde_index] = 0;
        __asm__ volatile("mfence" : : : "memory");
        if (aether_tlb_root_in_use(space->root_physical)) aether_tlb_flush();
        (void)aether_page_free(pt_address);
    }
    if (made_pd) {
        space_pdpt[pdpt_index] = 0;
        __asm__ volatile("mfence" : : : "memory");
        if (aether_tlb_root_in_use(space->root_physical)) aether_tlb_flush();
        (void)aether_page_free(pd_address);
    }
    return false;
}

bool aether_vm_space_unmap_page(struct aether_vm_space *space,
                                uint64_t virtual_address) {
    if (!space || space->root_physical == 0 || space->pdpt_physical == 0 ||
        virtual_address < AETHER_VM_USER_BASE ||
        virtual_address >= AETHER_VM_USER_LIMIT ||
        (virtual_address & (VM_PAGE_SIZE - 1u)) != 0 ||
        !find_user_region(space, virtual_address))
        return false;
    uint64_t *space_pdpt = (uint64_t *)(uintptr_t)space->pdpt_physical;
    uint32_t pdpt_index = (uint32_t)((virtual_address >> 30) & 0x1ffu);
    uint32_t pde_index = (uint32_t)((virtual_address >> 21) & 0x1ffu);
    uint32_t pte_index = (uint32_t)((virtual_address >> 12) & 0x1ffu);
    uint64_t pdpt_entry = space_pdpt[pdpt_index];
    if ((pdpt_entry & (VM_PRESENT | VM_USER)) != (VM_PRESENT | VM_USER))
        return false;
    uint64_t *pd = table_pointer(pdpt_entry);
    if (!pd) return false;
    uint64_t pde = pd[pde_index];
    if ((pde & (VM_PRESENT | VM_USER | VM_LARGE)) !=
        (VM_PRESENT | VM_USER))
        return false;
    uint64_t *pt = table_pointer(pde);
    if (!pt || (pt[pte_index] & (VM_PRESENT | VM_USER)) !=
               (VM_PRESENT | VM_USER))
        return false;
    pt[pte_index] = 0;
    __asm__ volatile("mfence" : : : "memory");
    uint64_t current_cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(current_cr3));
    if ((current_cr3 & VM_ADDRESS_MASK) == space->root_physical)
        invalidate_page(virtual_address);
    if (aether_tlb_root_in_use(space->root_physical)) aether_tlb_flush();
    if (reclaim_empty_page_table(&pd[pde_index])) {
        bool empty_pd = true;
        for (uint32_t i = 0; i < VM_DIRECTORY_COUNT; ++i) {
            if ((pd[i] & VM_PRESENT) != 0) empty_pd = false;
        }
        if (empty_pd) {
            space_pdpt[pdpt_index] = 0;
            __asm__ volatile("mfence" : : : "memory");
            if (aether_tlb_root_in_use(space->root_physical)) aether_tlb_flush();
            return aether_page_free(pdpt_entry & VM_ADDRESS_MASK);
        }
    }
    return true;
}

bool aether_vm_space_activate(const struct aether_vm_space *space) {
    if (!initialized || !space || space->root_physical == 0 ||
        space->pdpt_physical == 0)
        return false;
    __asm__ volatile("mov %0, %%cr3" : : "r"((uintptr_t)space->root_physical)
                     : "memory");
    aether_tlb_set_root(space->root_physical);
    return true;
}

void aether_vm_activate_kernel(void) {
    __asm__ volatile("mov %0, %%cr3" : : "r"((uintptr_t)pml4) : "memory");
    aether_tlb_set_root(0);
}

bool aether_vm_space_destroy(struct aether_vm_space *space) {
    if (!initialized || !space || space->root_physical == 0 ||
        space->pdpt_physical == 0)
        return false;
    uint64_t current_cr3;
    __asm__ volatile("mov %%cr3, %0" : "=r"(current_cr3));
    if ((current_cr3 & VM_ADDRESS_MASK) == space->root_physical ||
        aether_tlb_root_in_use(space->root_physical)) return false;
    uint64_t *space_pdpt = (uint64_t *)(uintptr_t)space->pdpt_physical;
    for (uint32_t d = (uint32_t)(AETHER_VM_USER_BASE >> 30);
         d < VM_DIRECTORY_COUNT; ++d) {
        uint64_t pdpt_entry = space_pdpt[d];
        if ((pdpt_entry & VM_PRESENT) == 0) continue;
        if ((pdpt_entry & VM_USER) == 0) return false;
        uint64_t *pd = table_pointer(pdpt_entry);
        if (!pd) return false;
        for (uint32_t i = 0; i < VM_DIRECTORY_COUNT; ++i) {
            uint64_t pde = pd[i];
            if ((pde & VM_PRESENT) == 0) continue;
            if ((pde & (VM_USER | VM_LARGE)) != VM_USER) return false;
            uint64_t *pt = table_pointer(pde);
            if (!pt) return false;
            if (!aether_page_free(pde & VM_ADDRESS_MASK)) return false;
        }
        if (!aether_page_free(pdpt_entry & VM_ADDRESS_MASK)) return false;
        space_pdpt[d] = 0;
    }
    uint64_t root_address = space->root_physical;
    uint64_t pdpt_address = space->pdpt_physical;
    if (!aether_page_free(pdpt_address) || !aether_page_free(root_address))
        return false;
    space->root_physical = 0;
    space->pdpt_physical = 0;
    space->region_count = 0;
    return true;
}

bool aether_vm_space_selftest(void) {
    struct aether_vm_space first = {0};
    struct aether_vm_space second = {0};
    const uint64_t user_address = AETHER_VM_USER_BASE + VM_PAGE_SIZE;
    const uint64_t readonly_address = user_address + 2u * VM_PAGE_SIZE;
    const uint64_t sparse_address = AETHER_VM_USER_BASE + UINT64_C(0x40000000);
    const uint64_t marker_first = UINT64_C(0x4154484552413031);
    const uint64_t marker_second = UINT64_C(0x4154484552413032);
    uint64_t first_page = 0;
    uint64_t second_page = 0;
    bool valid = aether_vm_space_create(&first) &&
                 aether_vm_space_create(&second);
    if (!valid) goto cleanup;
    valid = aether_vm_space_region_add(&first, user_address, 1,
                                       AETHER_VM_WRITE, 1, 0) && valid;
    valid = aether_vm_space_region_add(&second, user_address, 1,
                                       AETHER_VM_WRITE, 0, 1) && valid;
    valid = !aether_vm_space_region_add(&first,
        user_address - VM_PAGE_SIZE, 1, 0, 0, 0) && valid;
    valid = !aether_vm_space_region_add(&first, user_address, 1,
        AETHER_VM_WRITE, 0, 0) && valid;
    valid = !aether_vm_space_region_add(&second,
        user_address + VM_PAGE_SIZE, 1, 0, 0, 0) && valid;
    valid = !aether_vm_space_region_add(&first, AETHER_VM_USER_LIMIT, 1,
                                         0, 0, 0) && valid;
    valid = !aether_vm_space_region_add(&first, readonly_address, 1,
                                         AETHER_VM_USER, 0, 0) && valid;
    valid = aether_vm_space_region_add(&first, readonly_address, 1,
                                       0, 0, 0) && valid;
    valid = aether_vm_space_region_add(&first, sparse_address,
        UINT64_C(1) << 20, AETHER_VM_WRITE, 0, 0) && valid;
    first_page = aether_page_alloc();
    second_page = aether_page_alloc();
    if (first_page == 0 || second_page == 0) {
        valid = false;
        goto cleanup;
    }
    valid = aether_vm_space_map_page(&first, user_address, first_page,
                                     AETHER_VM_WRITE) && valid;
    valid = aether_vm_space_map_page(&second, user_address, second_page,
                                     AETHER_VM_WRITE) && valid;
    valid = !aether_vm_space_map_page(&first, readonly_address, first_page,
                                      AETHER_VM_WRITE) && valid;
    valid = aether_vm_space_map_page(&first, readonly_address, first_page, 0) &&
            valid;
    valid = !aether_vm_space_map_page(&first, user_address, first_page, 0) && valid;
    valid = !aether_vm_space_map_page(&first, user_address - VM_PAGE_SIZE,
                                      first_page, AETHER_VM_WRITE) && valid;
    valid = !aether_vm_space_map_page(&first, AETHER_VM_USER_BASE - VM_PAGE_SIZE,
                                      first_page, 0) && valid;
    valid = !aether_vm_space_map_page(&first, user_address,
                                      AETHER_VM_DIRECT_MAP_LIMIT, 0) && valid;
    uint64_t translated = 0, flags = 0;
    valid = aether_vm_space_translate(&first, user_address, &translated, &flags) &&
            translated == first_page && (flags & VM_USER) != 0 &&
            (flags & VM_WRITABLE) != 0 && valid;
    valid = aether_vm_space_translate(&second, user_address, &translated, &flags) &&
            translated == second_page && (flags & VM_USER) != 0 && valid;
    valid = !aether_vm_space_translate(&first, AETHER_VM_USER_LIMIT,
                                      &translated, &flags) && valid;
    valid = aether_vm_space_translate(&first, readonly_address,
                                      &translated, &flags) &&
            translated == first_page && (flags & VM_USER) != 0 &&
            (flags & VM_WRITABLE) == 0 && valid;
    if (!valid) goto cleanup;

    volatile uint64_t *user_word = (volatile uint64_t *)(uintptr_t)user_address;
    if (!aether_vm_space_activate(&first)) {
        valid = false;
        goto cleanup;
    }
    *user_word = marker_first;
    valid = aether_vm_space_destroy(&first) == false && valid;
    if (!aether_vm_space_activate(&second)) {
        valid = false;
        goto cleanup;
    }
    valid = *user_word == 0 && valid;
    *user_word = marker_second;
    if (!aether_vm_space_activate(&first)) {
        valid = false;
        goto cleanup;
    }
    valid = *user_word == marker_first && valid;
    valid = aether_vm_space_region_remove(&first, readonly_address) && valid;
    valid = aether_vm_space_unmap_page(&first, user_address) && valid;
    valid = !aether_vm_space_translate(&first, user_address, &translated, &flags) &&
            valid;
    valid = aether_vm_space_region_remove(&first, user_address) && valid;
    valid = !aether_vm_space_region_remove(&first, user_address) && valid;
    valid = aether_vm_space_region_remove(&first, sparse_address) && valid;
    aether_vm_activate_kernel();
    valid = aether_vm_space_region_remove(&second, user_address) && valid;
    valid = !aether_vm_space_translate(&second, user_address, &translated,
                                       &flags) && valid;

cleanup:
    aether_vm_activate_kernel();
    if (first.root_physical != 0)
        valid = aether_vm_space_destroy(&first) && valid;
    if (second.root_physical != 0)
        valid = aether_vm_space_destroy(&second) && valid;
    if (first_page != 0) valid = aether_page_free(first_page) && valid;
    if (second_page != 0) valid = aether_page_free(second_page) && valid;
    return valid;
}

bool aether_vm_mark_mmio(uint64_t address) {
    if (!initialized || !address || (address & (VM_PAGE_SIZE - 1u)) ||
        address >= AETHER_VM_DIRECT_MAP_LIMIT) return false;
    uint64_t *table;
    uint32_t index;
    if (!get_page_table(address, true, &table, &index)) return false;
    uint64_t entry = table[index];
    if (!(entry & VM_PRESENT) || (entry & VM_ADDRESS_MASK) != address ||
        (entry & VM_USER)) return false;
    /* Single-CPU bootstrap: flush cached lines before changing memory type. */
    __asm__ volatile("wbinvd" : : : "memory");
    table[index] = entry | VM_WRITE_THROUGH | VM_CACHE_DISABLE | VM_NX;
    __asm__ volatile("mfence" : : : "memory");
    invalidate_page(address);
    aether_tlb_flush();
    return true;
}

bool aether_vm_map_mmio(uint64_t address, uint64_t length, uintptr_t *base_out) {
    if (!initialized || !base_out || !address || !length || length > UINT64_MAX - address)
        return false;
    uint64_t end = address + length;
    if (address < AETHER_VM_DIRECT_MAP_LIMIT) {
        if (end > AETHER_VM_DIRECT_MAP_LIMIT) return false;
        for (uint64_t p = address & ~(VM_PAGE_SIZE - 1u); p < end; p += VM_PAGE_SIZE)
            if (!aether_vm_mark_mmio(p)) return false;
        *base_out = (uintptr_t)address;
        return true;
    }
    uint32_t eax = UINT32_C(0x80000000), ebx, ecx, edx;
    __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
    unsigned bits = 36;
    if (eax >= UINT32_C(0x80000008)) {
        eax = UINT32_C(0x80000008);
        __asm__ volatile("cpuid" : "+a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx));
        bits = eax & 0xffu;
    }
    if (bits < 32 || bits > 52 || end > (UINT64_C(1) << bits)) return false;
    uint64_t first = address & ~(VM_PAGE_SIZE - 1u);
    uint64_t span = ((end + VM_PAGE_SIZE - 1u) & ~(VM_PAGE_SIZE - 1u)) - first;
    for (uint32_t i = 0; i < mmio_map_count; ++i) {
        uint64_t start = mmio_maps[i].physical;
        if (first >= start && first - start <= mmio_maps[i].length &&
            span <= mmio_maps[i].length - (first - start)) {
            *base_out = mmio_maps[i].virtual_base + (uintptr_t)(address - start);
            return true;
        }
    }
    if (mmio_map_count == sizeof(mmio_maps) / sizeof(mmio_maps[0]) ||
        span > AETHER_VM_MMIO_LIMIT - mmio_next) return false;
    uintptr_t base = mmio_next;
    uint64_t mapped = 0;
    for (; mapped < span; mapped += VM_PAGE_SIZE) {
        uint64_t *table;
        uint32_t index;
        if (!kernel_region_lookup(base + mapped, true, &table, &index) ||
            (table[index] & VM_PRESENT)) break;
        table[index] = (first + mapped) | VM_PRESENT | VM_WRITABLE |
                       VM_WRITE_THROUGH | VM_CACHE_DISABLE | VM_NX;
        invalidate_page(base + mapped);
    }
    if (mapped != span) {
        while (mapped) {
            mapped -= VM_PAGE_SIZE;
            (void)kernel_region_unmap(base + mapped, 0);
        }
        return false;
    }
    __asm__ volatile("mfence" ::: "memory");
    aether_tlb_flush();
    mmio_maps[mmio_map_count].physical = first;
    mmio_maps[mmio_map_count].length = span;
    mmio_maps[mmio_map_count++].virtual_base = base;
    mmio_next += (uintptr_t)span;
    *base_out = base + (uintptr_t)(address - first);
    return true;
}

bool aether_vm_map_page(uint64_t virtual_address, uint64_t physical_address,
                        uint64_t flags) {
    if (!initialized || (virtual_address & (VM_PAGE_SIZE - 1u)) != 0 ||
        (physical_address & (VM_PAGE_SIZE - 1u)) != 0 ||
        virtual_address >= AETHER_VM_DIRECT_MAP_LIMIT ||
        physical_address >= AETHER_VM_DIRECT_MAP_LIMIT ||
        (flags & ~(VM_WRITABLE | VM_EXECUTE_POLICY | VM_WRITE_THROUGH |
                   VM_CACHE_DISABLE)) != 0 ||
        (flags & (VM_WRITABLE | VM_EXECUTE_POLICY)) ==
            (VM_WRITABLE | VM_EXECUTE_POLICY))
        return false;
    if (aether_vm_translate(virtual_address, 0, 0)) return false;
    uint64_t *table;
    uint32_t index;
    if (!get_page_table(virtual_address, true, &table, &index) ||
        (table[index] & VM_PRESENT) != 0)
        return false;
    table[index] = physical_address | VM_PRESENT |
                   (flags & (VM_WRITE_THROUGH | VM_CACHE_DISABLE)) |
                   pte_permissions(flags);
    __asm__ volatile("mfence" : : : "memory");
    invalidate_page(virtual_address);
    aether_tlb_flush();
    (void)coalesce_page_table((uint32_t)(virtual_address / VM_LARGE_PAGE_SIZE));
    return true;
}

bool aether_vm_unmap_page(uint64_t virtual_address) {
    if (!initialized || (virtual_address & (VM_PAGE_SIZE - 1u)) != 0 ||
        virtual_address >= AETHER_VM_DIRECT_MAP_LIMIT)
        return false;
    uint64_t *table;
    uint32_t index;
    if (!get_page_table(virtual_address, true, &table, &index) ||
        (table[index] & VM_PRESENT) == 0)
        return false;
    table[index] = 0;
    __asm__ volatile("mfence" : : : "memory");
    invalidate_page(virtual_address);
    aether_tlb_flush();
    uint64_t *pde = directory_entry(virtual_address);
    if (pde) (void)reclaim_empty_page_table(pde);
    return true;
}

bool aether_vm_selftest(void) {
    if (!initialized) return false;
    const uint64_t test_address = UINT64_C(0x3f000000);
    uint64_t physical = 0, flags = 0;
    bool valid = aether_vm_translate(test_address, &physical, &flags) &&
                 physical == test_address && (flags & VM_WRITABLE) != 0;
    valid = !aether_vm_map_page(test_address, test_address, AETHER_VM_WRITE) && valid;
    valid = !aether_vm_map_page(test_address + 1u, test_address, 0) && valid;
    valid = !aether_vm_map_page(test_address, AETHER_VM_DIRECT_MAP_LIMIT, 0) && valid;
    valid = aether_vm_unmap_page(test_address) && valid;
    valid = !aether_vm_translate(test_address, &physical, &flags) && valid;
    valid = aether_vm_translate(test_address + VM_PAGE_SIZE, &physical, &flags) &&
            physical == test_address + VM_PAGE_SIZE && valid;
    valid = aether_vm_map_page(test_address, test_address, 0) && valid;
    valid = aether_vm_translate(test_address, &physical, &flags) &&
            physical == test_address && (flags & VM_WRITABLE) == 0 && valid;
    valid = aether_vm_unmap_page(test_address) && valid;
    valid = aether_vm_map_page(test_address, test_address, AETHER_VM_WRITE) && valid;
    valid = aether_vm_translate(test_address, &physical, &flags) &&
            physical == test_address && (flags & VM_WRITABLE) != 0 && valid;
    valid = (*directory_entry(test_address) &
             VM_LARGE) != 0 && valid;

    const uint64_t empty_table_base = UINT64_C(0x3f200000);
    for (uint32_t i = 0; i < VM_DIRECTORY_COUNT; ++i) {
        if (!aether_vm_unmap_page(empty_table_base + (uint64_t)i * VM_PAGE_SIZE))
            valid = false;
    }
    valid = (*directory_entry(empty_table_base) & VM_PRESENT) == 0 && valid;
    valid = !aether_vm_translate(empty_table_base, &physical, &flags) && valid;

    const uint64_t high_table_base = UINT64_C(0x7f200000);
    for (uint32_t i = 0; i < VM_DIRECTORY_COUNT; ++i) {
        if (!aether_vm_unmap_page(high_table_base + (uint64_t)i * VM_PAGE_SIZE))
            valid = false;
    }
    valid = (*directory_entry(high_table_base) & VM_PRESENT) == 0 && valid;
    valid = !aether_vm_translate(high_table_base, &physical, &flags) && valid;

    uint64_t backing_page = aether_page_alloc_from(UINT64_C(0x40000000));
    if (backing_page == 0) backing_page = aether_page_alloc();
    if (backing_page == 0) return false;
    valid = aether_vm_map_page(high_table_base, backing_page, AETHER_VM_WRITE) && valid;
    valid = aether_vm_translate(high_table_base, &physical, &flags) &&
            physical == backing_page && (flags & VM_WRITABLE) != 0 && valid;
    valid = aether_vm_unmap_page(high_table_base) && valid;
    valid = !aether_vm_translate(high_table_base, &physical, &flags) && valid;
    valid = aether_page_free(backing_page) && valid;
    valid = (*directory_entry(empty_table_base) & VM_PRESENT) == 0 && valid;
    valid = aether_vm_translate(AETHER_VM_DIRECT_MAP_LIMIT - VM_PAGE_SIZE,
                                &physical, &flags) &&
            physical == AETHER_VM_DIRECT_MAP_LIMIT - VM_PAGE_SIZE && valid;
    valid = efi_runtime_high_identity_selftest() && valid;
    return valid;
}

bool aether_vm_seal_ap_trampoline(uint64_t address) {
    if (!initialized || address < 0x20000u || address > 0x9e000u ||
        (address & (VM_PAGE_SIZE - 1u))) return false;
    if (!protect_identity_range(address, address + VM_PAGE_SIZE, 0)) return false;
    invalidate_page(address);
    return true;
}
