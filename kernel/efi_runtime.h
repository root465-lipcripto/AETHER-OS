#ifndef AETHER_EFI_RUNTIME_H
#define AETHER_EFI_RUNTIME_H

#include <stdbool.h>
#include "boot_info.h"

bool aether_efi_trial_acknowledge(const struct aether_boot_info *boot_info);

#endif
