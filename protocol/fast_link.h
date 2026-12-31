#ifndef FAST_LINK_H
#define FAST_LINK_H

#include <cstdint>

namespace openflash
{
    // The UART stops at 115200 baud. For file data both sides switch the same cable to the GBA's
    // synchronous 32-bit mode. The ESP32 drives the clock (SC). The GBA sends on SO and receives
    // on SI. A block is its data as little-endian words, followed by their CRC32.
    constexpr uint16_t fast_block_size = 16384;

    // Tried in this order. Long or poor cables need the slower ones. 2 MHz is the most the GBA
    // supports. The real clocks are a little lower, see get_timing() in gba_link.cpp.
    constexpr uint16_t fast_clocks_khz[] = {2000, 1500, 1000, 500, 250};
    constexpr int fast_clock_count = sizeof(fast_clocks_khz) / sizeof(fast_clocks_khz[0]);

    constexpr uint32_t fast_crc_start = 0xFFFFFFFF;

    constexpr uint32_t fast_crc_table[16] = {0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4,
                                             0x4DB26158, 0x5005713C, 0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C,
                                             0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};

    // CRC32, 4 bits at a time. Always inlined so the GBA runs it from fast RAM between two words.
    __attribute__((always_inline)) inline uint32_t update_fast_crc(uint32_t crc, uint32_t word)
    {
        crc ^= word;

        for (int i = 0; i < 8; ++i)
            crc = (crc >> 4) ^ fast_crc_table[crc & 15];

        return crc;
    }
}

#endif // FAST_LINK_H
