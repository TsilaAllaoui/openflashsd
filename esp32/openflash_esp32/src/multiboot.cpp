#include "multiboot.h"

namespace openflash::multiboot
{
    namespace
    {
        constexpr size_t header_size = 0xC0;
        constexpr uint8_t palette = 0xD1;

        uint16_t read_half(const uint8_t *p)
        {
            return p[0] | (uint16_t(p[1]) << 8);
        }

        // BIOS normal-mode checksum, distinct from the OpenFlash packet CRC.
        uint16_t update_crc(uint16_t crc, uint32_t word)
        {
            uint32_t value = crc ^ word;
            for (int bit = 0; bit < 32; ++bit)
                value = (value >> 1) ^ ((value & 1) ? 0xC37Bu : 0u);
            return static_cast<uint16_t>(value);
        }
    }

    // GBATEK, BIOS Multi Boot, normal 32-bit transfer (single client ID 1).
    // https://rust-console.github.io/gbatek-gbaonly/#multiboot-transfer-protocol
    result send(link &cable, const uint8_t *image, size_t size)
    {
        if (!image || size < header_size + 0x100 || size > 0x40000 || size % 16 != 0)
            return result::invalid_image;

        // Confirm a stable response before sending any header data.
        for (int i = 0; i < 15; ++i)
            if (cable.exchange(0x6202) != 0x7202)
                return result::waiting;

        if (cable.exchange(0x6102) != 0x7202)
            return result::handshake_error;

        for (size_t pos = 0; pos < header_size; pos += 2)
        {
            const uint16_t remaining = (header_size - pos) / 2;
            if (cable.exchange(read_half(image + pos)) != ((remaining << 8) | 2))
                return result::header_error;
        }
        if (cable.exchange(0x6200) != 2 || cable.exchange(0x6202) != 0x7202)
            return result::header_error;

        uint16_t reply = 0;
        for (int i = 0; i < 100; ++i)
        {
            reply = cable.exchange(0x6300 | palette);
            if ((reply >> 8) == 0x73)
                break;
        }
        if ((reply >> 8) != 0x73)
            return result::handshake_error;

        const uint8_t client = reply & 0xFF;
        const uint8_t handshake = static_cast<uint8_t>(0x11 + client + 0xFF + 0xFF);
        if ((cable.exchange(0x6400 | handshake) >> 8) != 0x73)
            return result::handshake_error;

        cable.pause_ms(65);
        // The length excludes the header. If it is too long, the GBA consumes the
        // CRC polls below as image data and the checksums never match.
        reply = cable.exchange((size - header_size) / 4 - 0x34);
        if ((reply >> 8) != 0x73)
            return result::handshake_error;

        // Both absent clients contribute 0xFF to each seed.
        uint32_t seed = 0xFFFF0000u | (uint32_t(client) << 8) | palette;
        const uint32_t final_word = 0xFFFF0000u | ((reply & 0xFFu) << 8) | handshake;
        uint16_t crc = 0xC387;
        for (size_t pos = header_size; pos < size; pos += 4)
        {
            const uint32_t word = read_half(image + pos) | (uint32_t(read_half(image + pos + 2)) << 16);
            crc = update_crc(crc, word);
            seed = 0x6F646573u * seed + 1;
            const uint32_t address = 0x02000000u + pos;
            if (cable.exchange(word ^ (0u - address) ^ seed ^ 0x43202F2Fu) != static_cast<uint16_t>(pos))
                return result::transfer_error;

            // Give the ESP32 idle task time even for the largest image.
            if (pos % 4096 == 0)
                cable.pause_ms(1);
        }
        crc = update_crc(crc, final_word);
        for (int i = 0; i < 1000; ++i)
        {
            if (cable.exchange(0x65) == 0x75)
            {
                if (cable.exchange(0x66) != 0x75)
                    return result::handshake_error;
                return cable.exchange(crc) == crc ? result::success : result::crc_error;
            }
            cable.pause_ms(1);
        }
        return result::crc_timeout;
    }
}
