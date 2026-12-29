#pragma once

#include <cstddef>
#include <cstdint>

namespace openflash::esp32
{
    void boot_gba(const uint8_t *image, size_t size);
}
