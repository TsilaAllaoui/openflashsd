#pragma once

#include <cstddef>
#include <cstdint>

namespace openflash::multiboot
{
    // One GBA, BIOS normal mode. The upper half of each reply is the GBA's response.
    struct link
    {
        virtual uint16_t exchange(uint32_t word) = 0;
        virtual void pause_ms(unsigned ms) = 0;
    };

    enum class result
    {
        waiting,
        invalid_image,
        header_error,
        handshake_error,
        transfer_error,
        crc_timeout,
        crc_error,
        success
    };

    result send(link &cable, const uint8_t *image, size_t size);
}
