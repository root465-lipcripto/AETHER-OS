/* Optional provisioned A/B loader. The public key is compiled into the
   loader. Firmware authentication of this loader is a separate requirement. */
#include "../userspace/sha256.c"
#include "../userspace/rsa_verify.c"
#include "../userspace/update_manifest.c"
#include "../boot/boot_state.c"
#include "../boot/trial_ack.h"

static struct {
    uint64_t generation;
    uint64_t sequence;
    uint32_t slot;
    uint32_t flags;
} secure_boot_trial = { .slot = 255u };

/* GCC may lower aggregate initialization to memset even in freestanding mode. */
void *memset(void *destination, int value, size_t length) {
    volatile uint8_t *p = destination;
    for (size_t i = 0; i < length; ++i) p[i] = (uint8_t)value;
    return destination;
}

#ifndef AETHER_BOOT_KEY_BYTES
#error "Secure boot requires a provisioned public key"
#endif
static const uint8_t boot_modulus[] = AETHER_BOOT_KEY_BYTES;
static efi_char16 slot_a[] = {'\\','A','E','T','H','E','R','\\','S','L','O','T','A','.','P','K','G',0};
static efi_char16 slot_b[] = {'\\','A','E','T','H','E','R','\\','S','L','O','T','B','.','P','K','G',0};
static efi_char16 state_0[] = {'\\','A','E','T','H','E','R','\\','B','O','O','T','0','.','C','T','L',0};
static efi_char16 state_1[] = {'\\','A','E','T','H','E','R','\\','B','O','O','T','1','.','C','T','L',0};
static efi_char16 trial_ack_name[] = {'A','e','t','h','e','r','T','r','i','a','l','A','c','k',0};
static const struct efi_guid trial_ack_vendor = {
    UINT32_C(0xd6fbaa6f), UINT16_C(0xc2e7), UINT16_C(0x4f43),
    {0x9b, 0x24, 0x77, 0xb4, 0x17, 0xaa, 0x13, 0x01}
};

typedef efi_status (EFIAPI *efi_get_variable_fn)(efi_char16 *, struct efi_guid *,
                                                   uint32_t *, efi_uintn *, void *);
typedef efi_status (EFIAPI *efi_set_variable_fn)(efi_char16 *, struct efi_guid *,
                                                   uint32_t, efi_uintn, const void *);

struct efi_runtime_services_min {
    struct efi_table_header header;
    void *slots[14];
};

static void clear_trial_ack(struct efi_runtime_services_min *runtime) {
    enum { EFI_VARIABLE_NON_VOLATILE = 1u, EFI_VARIABLE_BOOTSERVICE_ACCESS = 2u,
           EFI_VARIABLE_RUNTIME_ACCESS = 4u };
    efi_set_variable_fn set_variable = (efi_set_variable_fn)runtime->slots[8];
    if (set_variable)
        (void)set_variable(trial_ack_name, (struct efi_guid *)&trial_ack_vendor,
                           EFI_VARIABLE_NON_VOLATILE | EFI_VARIABLE_BOOTSERVICE_ACCESS |
                               EFI_VARIABLE_RUNTIME_ACCESS,
                           0, 0);
}

static bool write_state(struct efi_system_table *st, efi_handle image, unsigned slot,
                        const struct aether_boot_state *state);

/* A matching kernel health record confirms one trial only after the next
   loader has read it and durably committed the updated A/B state. */
static bool consume_trial_ack(struct efi_system_table *st, efi_handle image,
                              struct aether_boot_state *state, int *current) {
    if (!st || !st->runtime_services || !state || !current || *current < 0 ||
        state->trial_slot == AETHER_BOOT_NO_TRIAL) return false;
    struct efi_runtime_services_min *runtime = st->runtime_services;
    if (runtime->header.signature != UINT64_C(0x56524553544e5552) ||
        runtime->header.header_size < sizeof(*runtime)) return false;
    efi_get_variable_fn get_variable = (efi_get_variable_fn)runtime->slots[6];
    if (!get_variable) return false;
    struct aether_trial_ack ack = {0};
    uint32_t attributes = 0;
    efi_uintn size = sizeof(ack);
    efi_status status = get_variable(trial_ack_name,
                                     (struct efi_guid *)&trial_ack_vendor,
                                     &attributes, &size, &ack);
    if (status & EFI_ERROR_BIT) return false;
    bool matches = size == sizeof(ack) && aether_trial_ack_valid(&ack) &&
                   attributes == (UINT32_C(1) | UINT32_C(2) | UINT32_C(4)) &&
                   ack.generation == state->generation &&
                   ack.sequence == state->trial_sequence &&
                   ack.slot == state->trial_slot &&
                   state->attempts < AETHER_BOOT_TRIAL_ATTEMPTS;
    if (matches) {
        struct aether_boot_state previous = *state;
        unsigned target = 1u - (unsigned)*current;
        if (aether_boot_state_confirm(state, ack.sequence) &&
            write_state(st, image, target, state)) {
            *current = (int)target;
            clear_trial_ack(runtime);
            debug_puts("AETHER signed trial health acknowledged; state confirmed\r\n");
            return true;
        }
        *state = previous;
    }
    return false;
}

static void secure_free(struct efi_system_table *st, void *p) {
    if (p) {
        struct efi_boot_services *bs = (struct efi_boot_services *)st->boot_services;
        ((efi_status (EFIAPI *)(void *))bs->slots[6])(p);
    }
}
static bool read_state(struct efi_system_table *st, efi_handle image, unsigned slot,
                       uint8_t out[AETHER_BOOT_STATE_SIZE]) {
    void *buffer = 0;
    efi_uintn size = 0;
    unsigned failure = 0;
    efi_status status = get_kernel_file(st, image, &buffer, &size, &failure,
        slot ? state_1 : state_0, AETHER_BOOT_STATE_SIZE);
    bool ok = !(status & EFI_ERROR_BIT) && size == AETHER_BOOT_STATE_SIZE;
    for (unsigned i = 0; i < AETHER_BOOT_STATE_SIZE; ++i)
        out[i] = ok ? ((const uint8_t *)buffer)[i] : 0;
    secure_free(st, buffer);
    return ok;
}
/* Only overwrite an existing fixed-size record, flush it, then reopen and
   compare. The other record remains untouched throughout this operation. */
static bool write_state(struct efi_system_table *st, efi_handle image, unsigned slot,
                        const struct aether_boot_state *state) {
    uint8_t encoded[AETHER_BOOT_STATE_SIZE], check[AETHER_BOOT_STATE_SIZE];
    if (!aether_boot_state_encode(state, encoded)) return false;
    struct efi_boot_services *bs = (struct efi_boot_services *)st->boot_services;
    efi_handle_protocol_fn handle = (efi_handle_protocol_fn)bs->slots[EFI_BS_HANDLE_PROTOCOL];
    struct efi_loaded_image_protocol *loaded = 0;
    struct efi_simple_file_system_protocol *fs = 0;
    struct efi_file_protocol *root = 0, *file = 0;
    if ((handle(image, &loaded_image_guid, (void **)&loaded) & EFI_ERROR_BIT) || !loaded ||
        (handle(loaded->device_handle, &simple_fs_guid, (void **)&fs) & EFI_ERROR_BIT) || !fs ||
        (fs->open_volume(fs, &root) & EFI_ERROR_BIT)) return false;
    efi_status status = root->open(root, &file, slot ? state_1 : state_0, 3u, 0);
    if (!(status & EFI_ERROR_BIT) && file) {
        efi_uintn size = sizeof(encoded);
        status = file->write(file, &size, encoded);
        if (!(status & EFI_ERROR_BIT) && size == sizeof(encoded)) status = file->flush(file);
        else status = EFI_ERROR_BIT | 2u;
        file->close(file);
    }
    root->close(root);
    return !(status & EFI_ERROR_BIT) && read_state(st, image, slot, check) &&
           aether_crypto_equal(encoded, check, sizeof(check));
}

/* Verify the entire signed package before inspecting the kernel header.
   The header may move between releases and must be on a page boundary. */
static bool load_slot(struct efi_system_table *st, efi_handle image, unsigned slot,
                      uint64_t sequence, void **buffer, efi_uintn *file_size,
                      efi_uintn *memory_size, efi_uintn *header_offset) {
    void *package = 0;
    efi_uintn size = 0;
    unsigned failure = 0;
    const efi_uintn prefix = AETHER_UPDATE_HEADER_SIZE + AETHER_UPDATE_SIGNATURE_SIZE;
    efi_status status = get_kernel_file(st, image, &package, &size, &failure,
        slot ? slot_b : slot_a, AETHER_UPDATE_MAX_PAYLOAD + prefix);
    if ((status & EFI_ERROR_BIT) || size < prefix || !sequence) {
        secure_free(st, package); return false;
    }
    uint8_t *bytes = package;
    struct aether_rsa_public key;
    struct aether_update_verifier verifier;
    bool ok = aether_rsa_public_set(&key, boot_modulus, sizeof(boot_modulus), 65537) &&
        aether_update_begin(&verifier, bytes, bytes + AETHER_UPDATE_HEADER_SIZE, &key, sequence - 1) == AETHER_UPDATE_OK &&
        verifier.manifest.kind == AETHER_UPDATE_KERNEL && verifier.manifest.sequence == sequence &&
        verifier.manifest.payload_size == size - prefix &&
        aether_update_feed(&verifier, bytes + prefix, size - prefix) == AETHER_UPDATE_OK &&
        aether_update_finish(&verifier) == AETHER_UPDATE_OK;
    if (!ok) { secure_free(st, package); return false; }
    efi_uintn payload_size = size - prefix, found = 0, memory = 0;
    bool seen = false;
    for (efi_uintn offset = 0; offset <= payload_size && payload_size - offset >= sizeof(struct aether_kernel_image_header);
         offset += EFI_PAGE_SIZE) {
        const struct aether_kernel_image_header *h =
            (const struct aether_kernel_image_header *)(const void *)(bytes + prefix + offset);
        if (h->magic != AETHER_KERNEL_IMAGE_MAGIC) continue;
        if (seen || h->memory_size > AETHER_UPDATE_MAX_PAYLOAD || h->memory_size < payload_size ||
            validate_kernel_image(bytes + prefix, payload_size, h->memory_size, offset)) {
            secure_free(st, package); return false;
        }
        seen = true; found = offset; memory = h->memory_size;
    }
    if (!seen) { secure_free(st, package); return false; }
    for (efi_uintn i = 0; i < payload_size; ++i) bytes[i] = bytes[prefix + i];
    *buffer = package; *file_size = payload_size; *memory_size = memory; *header_offset = found;
    return true;
}

/* 1 means ready, 0 means no usable trial, and -1 means persistence failed. */
static int load_trial(struct efi_system_table *st, efi_handle image, int current,
                      struct aether_boot_state *state, void **buffer,
                      efi_uintn *size, efi_uintn *memory, efi_uintn *offset) {
    if (state->trial_slot == AETHER_BOOT_NO_TRIAL || !state->attempts ||
        !load_slot(st, image, state->trial_slot, state->trial_sequence,
                   buffer, size, memory, offset)) return 0;
    if (!aether_boot_state_attempt(state) ||
        !write_state(st, image, 1u - (unsigned)current, state)) {
        secure_free(st, *buffer);
        *buffer = 0;
        return -1;
    }
    return 1;
}

static bool secure_kernel(struct efi_system_table *st, efi_handle image,
                          void **buffer, efi_uintn *size, efi_uintn *memory, efi_uintn *offset) {
    uint8_t first[AETHER_BOOT_STATE_SIZE], second[AETHER_BOOT_STATE_SIZE];
    struct aether_boot_state state;
    read_state(st, image, 0, first);
    read_state(st, image, 1, second);
    int current = aether_boot_state_select(first, second, &state);
    if (current < 0) { debug_puts("AETHER boot state invalid\r\n"); return false; }
    (void)consume_trial_ack(st, image, &state, &current);
    if (!load_slot(st, image, state.confirmed_slot, state.confirmed_sequence,
                   buffer, size, memory, offset)) {
        if (load_trial(st, image, current, &state, buffer, size, memory, offset) > 0) {
            secure_boot_trial.generation = state.generation;
            secure_boot_trial.sequence = state.trial_sequence;
            secure_boot_trial.slot = state.trial_slot;
            secure_boot_trial.flags = AETHER_BOOT_TRIAL_ACTIVE;
            debug_puts("AETHER recovery trial boot; confirmed slot rejected\r\n");
            return true;
        }
        debug_puts("AETHER confirmed slot rejected; recovery trial unavailable\r\n");
        return false;
    }
    if (state.trial_slot != AETHER_BOOT_NO_TRIAL) {
        void *trial = 0;
        efi_uintn trial_size = 0, trial_memory = 0, trial_offset = 0;
        int trial_result = load_trial(st, image, current, &state, &trial,
                                      &trial_size, &trial_memory, &trial_offset);
        if (trial_result > 0) {
            secure_free(st, *buffer);
            *buffer = trial; *size = trial_size; *memory = trial_memory; *offset = trial_offset;
            secure_boot_trial.generation = state.generation;
            secure_boot_trial.sequence = state.trial_sequence;
            secure_boot_trial.slot = state.trial_slot;
            secure_boot_trial.flags = AETHER_BOOT_TRIAL_ACTIVE;
            debug_puts("AETHER signed trial boot\r\n");
            return true;
        }
        if (trial_result < 0) {
            debug_puts("AETHER trial state write failed; using confirmed slot\r\n");
            return true;
        }
        if (aether_boot_state_abandon(&state))
            (void)write_state(st, image, 1u - (unsigned)current, &state);
        debug_puts("AETHER trial abandoned; using confirmed slot\r\n");
    } else debug_puts("AETHER signed confirmed boot\r\n");
    return true;
}
