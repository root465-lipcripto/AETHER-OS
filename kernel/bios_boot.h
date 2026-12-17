#ifndef AETHER_BIOS_BOOT_H
#define AETHER_BIOS_BOOT_H
#include <stdbool.h>
#include <stdint.h>
/* Decode the 32-byte record written by the GPT BIOS bootstrap. */
bool aether_bios_disk_guid(const uint8_t record[32], uint8_t guid[16]);
#endif
