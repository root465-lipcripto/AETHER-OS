#include "efi_min.h"
#include "../kernel/boot_info.h"
#include "../kernel/image_format.h"
#include "../boot/failure_codes.h"

#define ARRAY_COUNT(a) (sizeof(a) / sizeof((a)[0]))

#ifndef AETHER_KERNEL_MEMORY_SIZE
#define AETHER_KERNEL_MEMORY_SIZE 0x5000u
#endif
#ifndef AETHER_KERNEL_HEADER_OFFSET
#define AETHER_KERNEL_HEADER_OFFSET 0u
#endif

static struct efi_guid loaded_image_guid = {
    0x5b1b31a1, 0x9562, 0x11d2, {0x8e, 0x3f, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}
};
static struct efi_guid simple_fs_guid = {
    0x964e5b22, 0x6459, 0x11d2, {0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}
};
static struct efi_guid file_info_guid = {
    0x09576e92, 0x6d3f, 0x11d2, {0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}
};
static struct efi_guid device_path_guid = {
    0x09576e91, 0x6d3f, 0x11d2, {0x8e, 0x39, 0x00, 0xa0, 0xc9, 0x69, 0x72, 0x3b}
};
static struct efi_guid graphics_output_guid = {
    0x9042a9de, 0x23dc, 0x4a38, {0x96, 0xfb, 0x7a, 0xde, 0xd0, 0x80, 0x51, 0x6a}
};
static const struct efi_guid acpi20_guid = {
    0x8868e871, 0xe4f1, 0x11d3, {0xbc, 0x22, 0x00, 0x80, 0xc7, 0x3c, 0x88, 0x81}
};
static const struct efi_guid acpi10_guid = {
    0xeb9d2d30, 0x2d88, 0x11d3, {0x9a, 0x16, 0x00, 0x90, 0x27, 0x3f, 0xc1, 0x4d}
};
static int guid_equal(const struct efi_guid *a, const struct efi_guid *b) {
    if (a->data1 != b->data1 || a->data2 != b->data2 || a->data3 != b->data3) return 0;
    for (unsigned i = 0; i < 8; ++i) if (a->data4[i] != b->data4[i]) return 0;
    return 1;
}
/* A GPT hard-drive device-path node contains the partition's unique GUID.
   The kernel uses it to avoid mounting an unrelated disk's AFS volume. */
static int capture_boot_partition(struct efi_system_table *st, efi_handle image,
                                  struct aether_boot_info *info) {
    struct efi_boot_services *bs = (struct efi_boot_services *)st->boot_services;
    efi_handle_protocol_fn handle = (efi_handle_protocol_fn)bs->slots[EFI_BS_HANDLE_PROTOCOL];
    struct efi_loaded_image_protocol *loaded = 0;
    uint8_t *path = 0;
    if ((handle(image, &loaded_image_guid, (void **)&loaded) & EFI_ERROR_BIT) ||
        !loaded || (handle(loaded->device_handle, &device_path_guid, (void **)&path) & EFI_ERROR_BIT) ||
        !path) return -1;
    unsigned offset = 0;
    while (offset <= 4096u - 4u) {
        uint8_t *node = path + offset;
        unsigned length = node[2] | (unsigned)node[3] << 8;
        if (length < 4 || length > 4096u - offset) return -1;
        if (node[0] == 0x7f && node[1] == 0xff) return 0;
        if (node[0] == 4 && node[1] == 1) {
            if (length != 42) return -1;
            if (node[40] == 2 && node[41] == 2) {
                unsigned nonzero = 0;
                for (unsigned i = 0; i < 16; ++i) {
                    info->boot_esp_guid[i] = node[24 + i];
                    nonzero |= node[24 + i];
                }
                if (!nonzero) return -1;
                info->boot_device_flags = AETHER_BOOT_HAS_ESP;
                return 1;
            }
            return -1;
        }
        offset += length;
    }
    return -1;
}
static uint64_t find_acpi_rsdp(const struct efi_system_table *st) {
    uint64_t fallback = 0;
    if (!st->configuration_table || st->configuration_table_count > 4096) return 0;
    for (efi_uintn i = 0; i < st->configuration_table_count; ++i) {
        const struct efi_configuration_table *entry = &st->configuration_table[i];
        if (guid_equal(&entry->guid, &acpi20_guid)) return (uint64_t)(uintptr_t)entry->table;
        if (guid_equal(&entry->guid, &acpi10_guid)) fallback = (uint64_t)(uintptr_t)entry->table;
    }
    return fallback;
}
#ifndef AETHER_SECURE_BOOT
static efi_char16 kernel_path[] = {
    '\\', 'A', 'E', 'T', 'H', 'E', 'R', '\\', 'K', 'E', 'R', 'N', 'E', 'L', '.', 'B', 'I', 'N', 0
};
#endif
static efi_char16 boot_message[] = {'A','E','T','H','E','R',' ','U','E','F','I',' ','B','O','O','T','\r','\n',0};
static efi_char16 handoff_message[] = {'L','o','a','d','i','n','g',' ','k','e','r','n','e','l',' ','a','n','d',' ','e','x','i','t','i','n','g',' ','b','o','o','t',' ','s','e','r','v','i','c','e','s','\r','\n',0};
static const char debug_digits[] = "0123456789abcdef";


static inline void io_out8(uint16_t port, uint8_t value) {
    __asm__ volatile("outb %0, %1" : : "a"(value), "Nd"(port));
}
static void debug_init(void) {}
static void debug_puts(const char *s) {
    while (*s) io_out8(0xe9u, (uint8_t)*s++);
}
static void debug_hex(efi_status status) {
    debug_puts(" status=0x");
    for (int shift = 60; shift >= 0; shift -= 4) debug_puts((char[]){debug_digits[(status >> shift) & 15u], 0});
    debug_puts("\r\n");
}

#ifdef AETHER_UEFI_TEST_INJECT
/* Seed these in .data: the freestanding test-object converter rejects .bss
   relocations. efi_main replaces the service address and resets the counters. */
static uintptr_t test_real_services_address = 1u;
static unsigned test_page_calls = 1u, test_map_calls = 1u, test_pool_calls = 1u, test_exit_calls = 1u;
static efi_status EFIAPI test_allocate_pages(uint32_t type, uint32_t memory_type,
                                              efi_uintn pages, uint64_t *address) {
    ++test_page_calls;
#if AETHER_UEFI_TEST_INJECT == 1
    if (test_page_calls == 1u) { debug_puts("AETHER TEST injected AllocatePages failure\r\n"); return EFI_OUT_OF_RESOURCES; }
#elif AETHER_UEFI_TEST_INJECT == 6
    if (test_page_calls == 2u) { debug_puts("AETHER TEST injected boot-info allocation failure\r\n"); return EFI_OUT_OF_RESOURCES; }
#endif
    struct efi_boot_services *real = (struct efi_boot_services *)test_real_services_address;
    efi_allocate_pages_fn call = (efi_allocate_pages_fn)real->slots[EFI_BS_ALLOCATE_PAGES];
    return call(type, memory_type, pages, address);
}
static efi_status EFIAPI test_get_memory_map(efi_uintn *size, void *map, efi_uintn *key,
                                             efi_uintn *descriptor_size, uint32_t *version) {
    ++test_map_calls;
#if AETHER_UEFI_TEST_INJECT == 2
    if (test_map_calls == 1u) { debug_puts("AETHER TEST injected GetMemoryMap failure\r\n"); return EFI_OUT_OF_RESOURCES; }
#endif
    struct efi_boot_services *real = (struct efi_boot_services *)test_real_services_address;
    efi_get_memory_map_fn call = (efi_get_memory_map_fn)real->slots[EFI_BS_GET_MEMORY_MAP];
    return call(size, map, key, descriptor_size, version);
}
static efi_status EFIAPI test_allocate_pool(uint32_t type, efi_uintn size, void **buffer) {
    ++test_pool_calls;
#if AETHER_UEFI_TEST_INJECT == 3
    if (test_pool_calls == 1u) { debug_puts("AETHER TEST injected AllocatePool failure\r\n"); return EFI_OUT_OF_RESOURCES; }
#endif
    struct efi_boot_services *real = (struct efi_boot_services *)test_real_services_address;
    efi_allocate_pool_fn call = (efi_allocate_pool_fn)real->slots[EFI_BS_ALLOCATE_POOL];
    return call(type, size, buffer);
}
static efi_status EFIAPI test_exit_boot_services(efi_handle image, efi_uintn key) {
    ++test_exit_calls;
#if AETHER_UEFI_TEST_INJECT == 4
    if (test_exit_calls == 1u) { debug_puts("AETHER TEST injected one stale map key\r\n"); return EFI_INVALID_PARAMETER; }
#elif AETHER_UEFI_TEST_INJECT == 5
    debug_puts("AETHER TEST injected persistent ExitBootServices failure\r\n");
    return EFI_INVALID_PARAMETER;
#endif
    struct efi_boot_services *real = (struct efi_boot_services *)test_real_services_address;
    efi_exit_boot_services_fn call = (efi_exit_boot_services_fn)real->slots[EFI_BS_EXIT_BOOT_SERVICES];
    return call(image, key);
}
#endif

static efi_status output(struct efi_system_table *st, efi_char16 *message) {
    return st->console_out->output_string(st->console_out, message);
}

static void boot_failure(struct efi_system_table *st, unsigned code) {
    char record[] = "AETHER BOOT ERROR code=0x00\r\n";
    record[25] = debug_digits[(code >> 4) & 15u];
    record[26] = debug_digits[code & 15u];
    debug_puts(record);
    if (st) {
        efi_char16 message[sizeof(record)];
        for (unsigned i = 0; i < sizeof(record); ++i) message[i] = (uint8_t)record[i];
        (void)output(st, message);
    }
}

/* Boot services may be partially shut down after an exit attempt. */
__attribute__((noreturn)) static void boot_stop(void) {
    for (;;) __asm__ volatile("cli; hlt");
}

static efi_status allocate_pages(struct efi_boot_services *bs, efi_uintn pages, uint64_t *address) {
    efi_allocate_pages_fn fn = (efi_allocate_pages_fn)bs->slots[EFI_BS_ALLOCATE_PAGES];
    return fn(EFI_ALLOCATE_ANY_PAGES, EFI_LOADER_DATA, pages, address);
}

static void zero_bytes(void *memory, efi_uintn size) {
    volatile uint8_t *p = (volatile uint8_t *)memory;
    for (efi_uintn i = 0; i < size; ++i) p[i] = 0;
}

static uint32_t kernel_image_hash(const uint8_t *image, efi_uintn size, efi_uintn header_offset) {
    uint32_t hash = UINT32_C(0x811c9dc5);
    const efi_uintn hash_begin = header_offset + AETHER_KERNEL_IMAGE_HASH_OFFSET;
    const efi_uintn hash_end = hash_begin + sizeof(uint32_t);
    for (efi_uintn i = 0; i < size; ++i) {
        uint8_t byte = (i >= hash_begin && i < hash_end) ? 0u : image[i];
        hash = (hash ^ byte) * UINT32_C(0x01000193);
    }
    return hash;
}

static unsigned validate_kernel_image(const void *buffer, efi_uintn file_size,
                                 efi_uintn memory_size, efi_uintn header_offset) {
    const efi_uintn header_end = header_offset + sizeof(struct aether_kernel_image_header);
    if (file_size < header_end) return AETHER_BOOT_HEADER;
    const uint8_t *image = (const uint8_t *)buffer;
    const struct aether_kernel_image_header *header =
        (const struct aether_kernel_image_header *)(const void *)(image + header_offset);
    if (!(header->magic == AETHER_KERNEL_IMAGE_MAGIC &&
           header->version == AETHER_KERNEL_IMAGE_VERSION &&
           header->header_size == sizeof(*header) &&
           header->architecture == AETHER_KERNEL_ARCH_X86_64 &&
           header->flags == 0 && header->file_size == file_size &&
           header->memory_size == memory_size && header->entry_offset == 0 &&
           header->reserved == 0 && file_size <= memory_size)) return AETHER_BOOT_HEADER;
    return header->image_hash == kernel_image_hash(image, file_size, header_offset) ? 0u : AETHER_BOOT_CHECKSUM;
}

static efi_status get_kernel_file(struct efi_system_table *st, efi_handle image,
                                  void **kernel_buffer, efi_uintn *kernel_size,
                                  unsigned *failure, efi_char16 *path, efi_uintn max_size) {
    struct efi_boot_services *bs = (struct efi_boot_services *)st->boot_services;
    efi_handle_protocol_fn handle_protocol = (efi_handle_protocol_fn)bs->slots[EFI_BS_HANDLE_PROTOCOL];
    efi_allocate_pool_fn allocate_pool = (efi_allocate_pool_fn)bs->slots[EFI_BS_ALLOCATE_POOL];
    struct efi_loaded_image_protocol *loaded = 0;
    struct efi_simple_file_system_protocol *fs = 0;
    struct efi_file_protocol *root = 0, *kernel = 0;
    struct efi_file_info *info = 0;
    void *info_buffer = 0;
    efi_uintn info_size = 0;
    efi_status status;

    status = handle_protocol(image, &loaded_image_guid, (void **)&loaded);
    if (status & EFI_ERROR_BIT) { debug_puts("LoadedImage protocol failed\r\n"); return status; }
    status = handle_protocol(loaded->device_handle, &simple_fs_guid, (void **)&fs);
    if (status & EFI_ERROR_BIT) { debug_puts("SimpleFileSystem protocol failed\r\n"); return status; }
    status = fs->open_volume(fs, &root);
    if (status & EFI_ERROR_BIT) { debug_puts("OpenVolume failed\r\n"); return status; }
    status = root->open(root, &kernel, path, EFI_FILE_MODE_READ, 0);
    if (status & EFI_ERROR_BIT) { debug_puts("Kernel file open failed\r\n"); root->close(root); return status; }

    status = kernel->get_info(kernel, &file_info_guid, &info_size, 0);
    if (status != EFI_BUFFER_TOO_SMALL || info_size < sizeof(struct efi_file_info)) {
        debug_puts("Kernel GetInfo sizing failed\r\n");
        status = EFI_ERROR_BIT | 2u;
        goto cleanup;
    }
    *failure = AETHER_BOOT_ALLOCATION;
    status = allocate_pool(EFI_LOADER_DATA, info_size, &info_buffer);
    if (status & EFI_ERROR_BIT) { debug_puts("File info allocation failed\r\n"); goto cleanup; }
    *failure = AETHER_BOOT_FIRMWARE_IO;
    info = (struct efi_file_info *)info_buffer;
    status = kernel->get_info(kernel, &file_info_guid, &info_size, info);
    if (status & EFI_ERROR_BIT) { debug_puts("Kernel GetInfo failed\r\n"); goto cleanup; }
    if (info->file_size > max_size) {
        *failure = AETHER_BOOT_HEADER;
        status = EFI_ERROR_BIT | 2u;
        goto cleanup;
    }
    if (info->file_size == 0) {
        *failure = AETHER_BOOT_HEADER;
        debug_puts("Kernel image rejected: empty file\r\n");
        status = EFI_ERROR_BIT | 2u;
        goto cleanup;
    }

    *kernel_size = (efi_uintn)info->file_size;
    *failure = AETHER_BOOT_ALLOCATION;
    status = allocate_pool(EFI_LOADER_DATA, *kernel_size, kernel_buffer);
    if (status & EFI_ERROR_BIT) { debug_puts("Kernel buffer allocation failed\r\n"); goto cleanup; }
    *failure = AETHER_BOOT_FIRMWARE_IO;
    efi_uintn bytes_read = *kernel_size;
    status = kernel->read(kernel, &bytes_read, *kernel_buffer);
    if ((status & EFI_ERROR_BIT) || bytes_read != *kernel_size) {
        debug_puts("Kernel file read failed\r\n");
        if (!(status & EFI_ERROR_BIT)) status = EFI_ERROR_BIT | 2u;
        goto cleanup;
    }

cleanup:
    if (info_buffer) ((efi_status (EFIAPI *)(void *))bs->slots[6])(info_buffer);
    kernel->close(kernel);
    root->close(root);
    return status;
}

#ifdef AETHER_SECURE_BOOT
#include "secure_boot.inc"
#endif

static efi_status capture_memory_map(struct efi_boot_services *bs,
                                     void **map_buffer, efi_uintn *map_size,
                                     efi_uintn *map_capacity,
                                     efi_uintn *map_key, efi_uintn *descriptor_size,
                                     uint32_t *descriptor_version) {
    efi_get_memory_map_fn get_map = (efi_get_memory_map_fn)bs->slots[EFI_BS_GET_MEMORY_MAP];
    efi_allocate_pool_fn allocate_pool = (efi_allocate_pool_fn)bs->slots[EFI_BS_ALLOCATE_POOL];
    efi_uintn needed = 0;
    efi_status status = get_map(&needed, 0, map_key, descriptor_size, descriptor_version);
    if (status != EFI_BUFFER_TOO_SMALL || *descriptor_size == 0 ||
        *descriptor_size > 4096u || needed > 1024u * 1024u - *descriptor_size * 32u)
        return EFI_ERROR_BIT | 2u;

    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        efi_uintn capacity = needed + (*descriptor_size * 32u);
        if (*map_buffer) ((efi_status (EFIAPI *)(void *))bs->slots[6])(*map_buffer);
        status = allocate_pool(EFI_LOADER_DATA, capacity, map_buffer);
        if (status & EFI_ERROR_BIT) return status;
        *map_size = capacity;
        status = get_map(map_size, *map_buffer, map_key, descriptor_size, descriptor_version);
        if (status == EFI_SUCCESS) { *map_capacity = capacity; return status; }
        if (status != EFI_BUFFER_TOO_SMALL) return status;
        needed = *map_size;
    }
    return EFI_ERROR_BIT | 9u;
}

static void capture_framebuffer(struct efi_boot_services *bs,
                                struct aether_boot_info *info) {
    efi_locate_protocol_fn locate_protocol =
        (efi_locate_protocol_fn)bs->slots[EFI_BS_LOCATE_PROTOCOL];
    struct efi_graphics_output_protocol *gop = 0;
    efi_status status = locate_protocol(&graphics_output_guid, 0, (void **)&gop);
    if ((status & EFI_ERROR_BIT) || !gop || !gop->mode || !gop->mode->info ||
        gop->mode->size_of_info < sizeof(*gop->mode->info)) {
        debug_puts("GOP unavailable; continuing without framebuffer\r\n");
        return;
    }

    const struct efi_graphics_output_mode_information *mode = gop->mode->info;
    uint32_t format = 0;
    if (mode->pixel_format == 0u) format = AETHER_FRAMEBUFFER_PIXEL_RGBX8;
    if (mode->pixel_format == 1u) format = AETHER_FRAMEBUFFER_PIXEL_BGRX8;
    if (mode->version != 0u || format == 0u ||
        mode->horizontal_resolution == 0u || mode->vertical_resolution == 0u ||
        mode->pixels_per_scanline < mode->horizontal_resolution ||
        gop->mode->framebuffer_base == 0 || gop->mode->framebuffer_size == 0) {
        debug_puts("GOP mode unsupported; continuing without framebuffer\r\n");
        return;
    }

    info->framebuffer_address = gop->mode->framebuffer_base;
    info->framebuffer_size = gop->mode->framebuffer_size;
    info->framebuffer_width = mode->horizontal_resolution;
    info->framebuffer_height = mode->vertical_resolution;
    info->framebuffer_pixels_per_scanline = mode->pixels_per_scanline;
    info->framebuffer_pixel_format = format;
    debug_puts("GOP framebuffer captured\r\n");
}

__attribute__((ms_abi)) efi_status efi_main(efi_handle image, struct efi_system_table *st) {
#ifdef AETHER_UEFI_TEST_INJECT
    struct efi_boot_services test_services;
    struct efi_boot_services *real_services = (struct efi_boot_services *)st->boot_services;
    test_real_services_address = (uintptr_t)real_services;
    test_page_calls = test_map_calls = test_pool_calls = test_exit_calls = 0;
    test_services.header.signature = real_services->header.signature;
    test_services.header.revision = real_services->header.revision;
    test_services.header.header_size = real_services->header.header_size;
    test_services.header.crc32 = real_services->header.crc32;
    test_services.header.reserved = real_services->header.reserved;
    for (unsigned i = 0; i < ARRAY_COUNT(test_services.slots); ++i)
        test_services.slots[i] = real_services->slots[i];
    test_services.slots[EFI_BS_ALLOCATE_PAGES] = test_allocate_pages;
    test_services.slots[EFI_BS_GET_MEMORY_MAP] = test_get_memory_map;
    test_services.slots[EFI_BS_ALLOCATE_POOL] = test_allocate_pool;
    test_services.slots[EFI_BS_EXIT_BOOT_SERVICES] = test_exit_boot_services;
    st->boot_services = &test_services;
#endif
    struct efi_boot_services *bs = (struct efi_boot_services *)st->boot_services;
    efi_get_memory_map_fn get_memory_map = (efi_get_memory_map_fn)bs->slots[EFI_BS_GET_MEMORY_MAP];
    efi_exit_boot_services_fn exit_boot_services = (efi_exit_boot_services_fn)bs->slots[EFI_BS_EXIT_BOOT_SERVICES];
    void *kernel_file = 0, *memory_map = 0;
    efi_uintn kernel_file_size = 0, map_size = 0, map_capacity = 0, map_key = 0, descriptor_size = 0;
    uint32_t descriptor_version = 0;
    uint64_t kernel_address = 0, boot_info_address = 0;
    efi_status status;
    unsigned failure = AETHER_BOOT_FIRMWARE_IO;

    debug_init();
    debug_puts("AETHER EFI entry\r\n");
    (void)output(st, boot_message);
    debug_puts("Opening kernel file\r\n");
    efi_uintn kernel_memory_size = AETHER_KERNEL_MEMORY_SIZE;
    efi_uintn kernel_header_offset = AETHER_KERNEL_HEADER_OFFSET;
#ifdef AETHER_SECURE_BOOT
    if (!secure_kernel(st, image, &kernel_file, &kernel_file_size, &kernel_memory_size, &kernel_header_offset)) {
        boot_failure(st, AETHER_BOOT_HEADER);
        return EFI_ERROR_BIT | 2u;
    }
#else
    status = get_kernel_file(st, image, &kernel_file, &kernel_file_size, &failure,
                             kernel_path, EFI_MAX_KERNEL_FILE);
    if (status & EFI_ERROR_BIT) { debug_puts("Kernel file stage failed"); debug_hex(status); boot_failure(st, failure); return status; }
#endif
    debug_puts("Kernel file read\r\n");
    failure = validate_kernel_image(kernel_file, kernel_file_size, kernel_memory_size, kernel_header_offset);
    if (failure) {
        debug_puts("Kernel image rejected: header, bounds, or hash mismatch\r\n");
        boot_failure(st, failure);
        return EFI_ERROR_BIT | 2u;
    }
    const efi_uintn kernel_pages = (kernel_memory_size + EFI_PAGE_SIZE - 1u) / EFI_PAGE_SIZE;
    status = allocate_pages(bs, kernel_pages, &kernel_address);
    if (status & EFI_ERROR_BIT) { debug_puts("Kernel page allocation failed"); debug_hex(status); boot_failure(st, AETHER_BOOT_ALLOCATION); return status; }
    debug_puts("Kernel pages allocated\r\n");
    zero_bytes((void *)(uintptr_t)kernel_address, kernel_pages * EFI_PAGE_SIZE);
    for (efi_uintn i = 0; i < kernel_file_size; ++i)
        ((uint8_t *)(uintptr_t)kernel_address)[i] = ((uint8_t *)kernel_file)[i];
    ((efi_status (EFIAPI *)(void *))bs->slots[6])(kernel_file);

    status = allocate_pages(bs, 1, &boot_info_address);
    if (status & EFI_ERROR_BIT) { boot_failure(st, AETHER_BOOT_ALLOCATION); return status; }
    struct aether_boot_info *info = (struct aether_boot_info *)(uintptr_t)boot_info_address;
    zero_bytes(info, EFI_PAGE_SIZE);
    info->magic = AETHER_BOOT_INFO_MAGIC;
    info->version = AETHER_BOOT_INFO_VERSION;
    info->size = sizeof(*info);
    info->firmware_type = AETHER_FIRMWARE_UEFI;
    info->efi_runtime_services = (uint64_t)(uintptr_t)st->runtime_services;
#ifdef AETHER_SECURE_BOOT
    if (secure_boot_trial.flags & AETHER_BOOT_TRIAL_ACTIVE) {
        info->boot_trial_generation = secure_boot_trial.generation;
        info->boot_trial_sequence = secure_boot_trial.sequence;
        info->boot_trial_slot = secure_boot_trial.slot;
        info->boot_trial_flags = secure_boot_trial.flags;
    }
#endif
    info->kernel_address = kernel_address;
    info->kernel_file_size = kernel_file_size;
    info->kernel_memory_size = kernel_memory_size;
    info->acpi_rsdp_address = find_acpi_rsdp(st);
    if (capture_boot_partition(st, image, info) < 0) {
        debug_puts("Boot device path unavailable or invalid\r\n");
        boot_failure(st, AETHER_BOOT_FIRMWARE_IO);
        return EFI_ERROR_BIT | 2u;
    }
    /* Reserve the SIPI trampoline and its mailbox before ExitBootServices.
       Failure leaves the machine usable with one processor. */
    uint64_t ap_startup = UINT64_C(0x9ffff);
    efi_allocate_pages_fn allocate = (efi_allocate_pages_fn)bs->slots[EFI_BS_ALLOCATE_PAGES];
    if (!(allocate(EFI_ALLOCATE_MAX_ADDRESS, EFI_LOADER_DATA, 2, &ap_startup) & EFI_ERROR_BIT))
        info->ap_startup_address = ap_startup;
    capture_framebuffer(bs, info);

    (void)output(st, handoff_message);
    status = capture_memory_map(bs, &memory_map, &map_size, &map_capacity, &map_key,
                               &descriptor_size, &descriptor_version);
    if (status & EFI_ERROR_BIT) { debug_puts("Memory map stage failed"); debug_hex(status); boot_failure(st, AETHER_BOOT_MEMORY_MAP); return status; }
    debug_puts("Memory map captured\r\n");
    info->memory_map_address = (uint64_t)(uintptr_t)memory_map;
    info->memory_map_size = map_size;
    info->memory_descriptor_size = descriptor_size;
    info->memory_descriptor_version = descriptor_version;

    debug_puts("ExitBootServices\r\n");
    for (unsigned attempt = 0; attempt < 4; ++attempt) {
        status = exit_boot_services(image, map_key);
        if (status == EFI_SUCCESS) break;
        if (attempt == 3) { debug_puts("ExitBootServices failed"); debug_hex(status); boot_failure(0, AETHER_BOOT_EXIT); boot_stop(); }
        map_size = map_capacity;
        status = get_memory_map(&map_size, memory_map, &map_key,
                                &descriptor_size, &descriptor_version);
        if (status == EFI_BUFFER_TOO_SMALL && descriptor_size && descriptor_size <= 4096u &&
            map_size <= 1024u * 1024u - descriptor_size * 32u) {
            efi_uintn new_capacity = map_size + descriptor_size * 32u;
            void *new_map = 0;
            efi_allocate_pool_fn allocate_pool = (efi_allocate_pool_fn)bs->slots[EFI_BS_ALLOCATE_POOL];
            status = allocate_pool(EFI_LOADER_DATA, new_capacity, &new_map);
            if (!(status & EFI_ERROR_BIT)) {
                ((efi_status (EFIAPI *)(void *))bs->slots[6])(memory_map);
                memory_map = new_map;
                map_capacity = new_capacity;
                map_size = map_capacity;
                status = get_memory_map(&map_size, memory_map, &map_key,
                                        &descriptor_size, &descriptor_version);
            }
        }
        if (status & EFI_ERROR_BIT) { boot_failure(0, AETHER_BOOT_MEMORY_MAP); boot_stop(); }
        info->memory_map_address = (uint64_t)(uintptr_t)memory_map;
        info->memory_map_size = map_size;
        info->memory_descriptor_size = descriptor_size;
        info->memory_descriptor_version = descriptor_version;
    }

    debug_puts("Boot services exited; jumping to kernel\r\n");
    /* UEFI x64 boot services use identity mappings until the OS changes them. */
    typedef void (__attribute__((sysv_abi)) *kernel_entry_fn)(struct aether_boot_info *);
    kernel_entry_fn entry = (kernel_entry_fn)(uintptr_t)kernel_address;
    entry(info);
    for (;;) __asm__ volatile("cli; hlt");
}
