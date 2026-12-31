#ifndef CART_CONTENT_H
#define CART_CONTENT_H

#include <cstdint>

#include "bn_common.h"

namespace openflash
{
    namespace gba
    {
        // Compares the cartridge with the data it should hold. Works the same for every flash chip.
        // Offsets and sizes must be multiples of 4.
        namespace cart_content
        {
            enum class state
            {
                SAME,     // Already holds the data
                BLANK,    // Erased, ready to be programmed
                DIFFERENT // Must be erased first
            };

            // Order-sensitive sum, much faster than a CRC32.
            struct checksum
            {
                uint32_t sum = 0;
                uint32_t sum_of_sums = 0;

                bool operator==(const checksum &other) const
                {
                    return sum == other.sum && sum_of_sums == other.sum_of_sums;
                }
            };

            BN_CODE_IWRAM state compare(uint32_t offset, const uint32_t *data, int size);
            BN_CODE_IWRAM bool is_blank(uint32_t offset, int size);
            BN_CODE_IWRAM void add_to_checksum(checksum &result, const uint32_t *data, int size);
            BN_CODE_IWRAM checksum get_checksum(uint32_t offset, int size);
        }
    }
}

#endif // CART_CONTENT_H
