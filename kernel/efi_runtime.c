#include "efi_runtime.h"
#include "../boot/trial_ack.h"
#include "vm.h"

#define EFI_RUNTIME_TABLE_SIGNATURE UINT64_C(0x56524553544e5552)
#define EFI_VARIABLE_NON_VOLATILE UINT32_C(0x00000001)
#define EFI_VARIABLE_BOOTSERVICE_ACCESS UINT32_C(0x00000002)
#define EFI_VARIABLE_RUNTIME_ACCESS UINT32_C(0x00000004)
#define EFI_VARIABLE_ATTRS (EFI_VARIABLE_NON_VOLATILE | \
                            EFI_VARIABLE_BOOTSERVICE_ACCESS | \
                            EFI_VARIABLE_RUNTIME_ACCESS)

struct efi_table_header {
    uint64_t signature;
    uint32_t revision;
    uint32_t header_size;
    uint32_t crc32;
    uint32_t reserved;
};

struct efi_guid {
    uint32_t data1;
    uint16_t data2;
    uint16_t data3;
    uint8_t data4[8];
};

typedef uint64_t (__attribute__((ms_abi)) *efi_set_variable_fn)(
    const uint16_t *name, const struct efi_guid *vendor, uint32_t attributes,
    uint64_t data_size, const void *data);

struct efi_runtime_services {
    struct efi_table_header header;
    void *slots[14];
};

static const uint16_t trial_ack_name[] = {
    'A','e','t','h','e','r','T','r','i','a','l','A','c','k',0
};
static const struct efi_guid trial_ack_vendor = {
    UINT32_C(0xd6fbaa6f), UINT16_C(0xc2e7), UINT16_C(0x4f43),
    {0x9b, 0x24, 0x77, 0xb4, 0x17, 0xaa, 0x13, 0x01}
};

bool aether_efi_trial_acknowledge(const struct aether_boot_info *boot_info) {
    if (!boot_info || boot_info->magic != AETHER_BOOT_INFO_MAGIC ||
        boot_info->version != AETHER_BOOT_INFO_VERSION ||
        boot_info->size < sizeof(*boot_info) ||
        boot_info->firmware_type != AETHER_FIRMWARE_UEFI ||
        !(boot_info->boot_trial_flags & AETHER_BOOT_TRIAL_ACTIVE) ||
        boot_info->boot_trial_slot >= 2u || !boot_info->boot_trial_generation ||
        !boot_info->boot_trial_sequence || !aether_vm_efi_runtime_ready() ||
        boot_info->efi_runtime_services >= AETHER_VM_EFI_IDENTITY_LIMIT ||
        boot_info->efi_runtime_services > AETHER_VM_EFI_IDENTITY_LIMIT - 136u)
        return false;

    struct efi_runtime_services *services =
        (struct efi_runtime_services *)(uintptr_t)boot_info->efi_runtime_services;
    if (services->header.signature != EFI_RUNTIME_TABLE_SIGNATURE ||
        services->header.header_size < 136u || services->header.header_size > 4096u)
        return false;
    efi_set_variable_fn set_variable = (efi_set_variable_fn)services->slots[8];
    uintptr_t function = (uintptr_t)set_variable;
    if (!function || function >= AETHER_VM_DIRECT_MAP_LIMIT) return false;
    uint64_t physical = 0, flags = 0;
    if (!aether_vm_efi_runtime_translate(function, &physical, &flags) || physical != function ||
        (flags & AETHER_VM_NX) ||
        !aether_vm_efi_runtime_translate(boot_info->efi_runtime_services, &physical, &flags) ||
        physical != boot_info->efi_runtime_services || !(flags & AETHER_VM_NX))
        return false;

    struct aether_trial_ack ack;
    aether_trial_ack_init(&ack, boot_info->boot_trial_generation,
                          boot_info->boot_trial_sequence,
                          boot_info->boot_trial_slot);
    uint64_t status = set_variable(trial_ack_name, &trial_ack_vendor,
                                   EFI_VARIABLE_ATTRS, sizeof(ack), &ack);
    return status == 0;
}

_Static_assert(sizeof(struct efi_runtime_services) == 136,
               "UEFI Runtime Services table layout");
