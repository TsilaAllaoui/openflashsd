#pragma once

#include <cstddef>
#include <cstdint>

#include "i_fast_link.h"

namespace openflash::esp32
{
    void boot_gba(const uint8_t *image, size_t size);

    class gba_fast_link final : public i_fast_link
    {
    public:
        void receive(uint32_t *words, size_t count, unsigned clock_khz) override;
        void send(const uint32_t *words, size_t count, unsigned clock_khz) override;
    };
}
