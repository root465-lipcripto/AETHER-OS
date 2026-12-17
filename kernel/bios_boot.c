#include "bios_boot.h"

bool aether_bios_disk_guid(const uint8_t record[32], uint8_t guid[16]) {
    static const uint8_t magic[8] = {'A', 'E', 'T', 'H', 'B', 'I', 'O', 'S'};
    if (!record || !guid) return false;
    for (unsigned i = 0; i < 8; ++i)
        if (record[i] != magic[i]) return false;
    uint32_t crc = ~0u;
    for (unsigned i = 0; i < 24; ++i) {
        crc ^= record[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ ((0u - (crc & 1u)) & 0xedb88320u);
    }
    uint32_t stored = (uint32_t)record[24] | (uint32_t)record[25] << 8 |
                      (uint32_t)record[26] << 16 | (uint32_t)record[27] << 24;
    if (~crc != stored || record[28] || record[29] || record[30] || record[31]) return false;
    uint8_t any = 0;
    for (unsigned i = 0; i < 16; ++i) any |= record[8 + i];
    if (!any) return false;
    for (unsigned i = 0; i < 16; ++i) guid[i] = record[8 + i];
    return true;
}
