#ifndef AETHER_EFI_MIN_H
#define AETHER_EFI_MIN_H

#include <stddef.h>
#include <stdint.h>

/* Minimal x64 UEFI ABI declarations. Layouts and GUIDs follow UEFI 2.10. */
typedef uint64_t efi_status;
typedef uint64_t efi_uintn;
typedef uint16_t efi_char16;
typedef void *efi_handle;
#define EFIAPI __attribute__((ms_abi))
#define EFI_ERROR_BIT (UINT64_C(1) << 63)
#define EFI_SUCCESS UINT64_C(0)
#define EFI_BUFFER_TOO_SMALL (EFI_ERROR_BIT | UINT64_C(5))
#define EFI_ALLOCATE_ANY_PAGES 0u
#define EFI_LOADER_DATA 2u
#define EFI_FILE_MODE_READ UINT64_C(1)
#define EFI_PAGE_SIZE 4096u
#define EFI_MAX_KERNEL_FILE (16u * 1024u * 1024u)

struct efi_guid {
    uint32_t data1;
    uint16_t data2;
    uint16_t data3;
    uint8_t data4[8];
};

struct efi_table_header {
    uint64_t signature;
    uint32_t revision;
    uint32_t header_size;
    uint32_t crc32;
    uint32_t reserved;
};

struct efi_simple_text_output_protocol {
    void *reset;
    efi_status (EFIAPI *output_string)(struct efi_simple_text_output_protocol *, efi_char16 *);
};

struct efi_system_table {
    struct efi_table_header header;
    efi_char16 *firmware_vendor;
    uint32_t firmware_revision;
    uint32_t _padding;
    efi_handle console_in_handle;
    void *console_in;
    efi_handle console_out_handle;
    struct efi_simple_text_output_protocol *console_out;
    efi_handle standard_error_handle;
    struct efi_simple_text_output_protocol *standard_error;
    void *runtime_services;
    void *boot_services;
};

/* Boot Services slots are kept as pointers so unused revisions cannot shift
   the function indexes used by this loader. */
struct efi_boot_services {
    struct efi_table_header header;
    void *slots[37];
};

enum {
    EFI_BS_ALLOCATE_PAGES = 2,
    EFI_BS_GET_MEMORY_MAP = 4,
    EFI_BS_ALLOCATE_POOL = 5,
    EFI_BS_HANDLE_PROTOCOL = 16,
    EFI_BS_EXIT_BOOT_SERVICES = 26
};

typedef efi_status (EFIAPI *efi_allocate_pages_fn)(uint32_t, uint32_t, efi_uintn, uint64_t *);
typedef efi_status (EFIAPI *efi_get_memory_map_fn)(efi_uintn *, void *, efi_uintn *, efi_uintn *, uint32_t *);
typedef efi_status (EFIAPI *efi_allocate_pool_fn)(uint32_t, efi_uintn, void **);
typedef efi_status (EFIAPI *efi_handle_protocol_fn)(efi_handle, struct efi_guid *, void **);
typedef efi_status (EFIAPI *efi_exit_boot_services_fn)(efi_handle, efi_uintn);

struct efi_loaded_image_protocol {
    uint32_t revision;
    uint32_t _padding;
    efi_handle parent_handle;
    struct efi_system_table *system_table;
    efi_handle device_handle;
    void *file_path;
    void *reserved;
    uint32_t load_options_size;
    uint32_t _padding2;
    void *load_options;
    void *image_base;
    uint64_t image_size;
    uint32_t image_code_type;
    uint32_t image_data_type;
    void *unload;
};

struct efi_file_protocol;
typedef efi_status (EFIAPI *efi_file_open_fn)(struct efi_file_protocol *, struct efi_file_protocol **,
                                                efi_char16 *, uint64_t, uint64_t);
typedef efi_status (EFIAPI *efi_file_close_fn)(struct efi_file_protocol *);
typedef efi_status (EFIAPI *efi_file_read_fn)(struct efi_file_protocol *, efi_uintn *, void *);
typedef efi_status (EFIAPI *efi_file_get_info_fn)(struct efi_file_protocol *, struct efi_guid *, efi_uintn *, void *);

struct efi_file_protocol {
    uint64_t revision;
    efi_file_open_fn open;
    efi_file_close_fn close;
    void *delete_file;
    efi_file_read_fn read;
    void *write;
    void *get_position;
    void *set_position;
    efi_file_get_info_fn get_info;
};

struct efi_simple_file_system_protocol {
    uint64_t revision;
    efi_status (EFIAPI *open_volume)(struct efi_simple_file_system_protocol *, struct efi_file_protocol **);
};

struct efi_file_info {
    uint64_t size;
    uint64_t file_size;
    uint64_t physical_size;
    uint8_t timestamps_and_attributes[56];
    efi_char16 file_name[];
};

_Static_assert(sizeof(struct efi_table_header) == 24, "UEFI table header layout");
_Static_assert(offsetof(struct efi_system_table, console_out) == 64, "UEFI system table layout");
_Static_assert(offsetof(struct efi_system_table, boot_services) == 96, "UEFI system table layout");
_Static_assert(offsetof(struct efi_boot_services, slots[EFI_BS_ALLOCATE_PAGES]) == 40, "UEFI boot service index");
_Static_assert(offsetof(struct efi_boot_services, slots[EFI_BS_GET_MEMORY_MAP]) == 56, "UEFI boot service index");
_Static_assert(offsetof(struct efi_boot_services, slots[EFI_BS_ALLOCATE_POOL]) == 64, "UEFI boot service index");
_Static_assert(offsetof(struct efi_boot_services, slots[EFI_BS_HANDLE_PROTOCOL]) == 152, "UEFI boot service index");
_Static_assert(offsetof(struct efi_boot_services, slots[EFI_BS_EXIT_BOOT_SERVICES]) == 232, "UEFI boot service index");
_Static_assert(offsetof(struct efi_loaded_image_protocol, device_handle) == 24, "loaded image layout");
_Static_assert(offsetof(struct efi_file_protocol, read) == 32, "file protocol layout");
_Static_assert(offsetof(struct efi_file_protocol, get_info) == 64, "file protocol layout");
_Static_assert(offsetof(struct efi_file_info, file_name) == 80, "file info layout");

#endif
