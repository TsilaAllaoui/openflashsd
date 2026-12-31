#ifndef GBA_FAST_PORT_H
#define GBA_FAST_PORT_H

#include <cstdint>

#include "bn_common.h"

namespace openflash
{
    namespace gba
    {
#ifdef USELUASERVER
        constexpr bool fast_link_available = false; // mGBA scripts have no link cable clock
#else
        constexpr bool fast_link_available = true;
#endif

        // Call right after sending a WRITE_FAST or READ_FAST packet. Data must be aligned to 4 bytes.
        // False when the ESP32 did not start the clock, or when received data is damaged. The UART
        // works again afterwards.
        bool send_fast_block(const uint8_t *data, int size);
        bool receive_fast_block(uint8_t *data, int size);

        // Transfer the words and their CRC. The port must already be in 32-bit mode.
        BN_CODE_IWRAM bool shift_out_words(const uint32_t *words, int count);
        BN_CODE_IWRAM bool shift_in_words(uint32_t *words, int count);
    }
}

#endif // GBA_FAST_PORT_H
