#include "multiboot.h"

#include <iostream>
#include <stdexcept>
#include <vector>

using namespace openflash::multiboot;

namespace
{
    void check(bool valid)
    {
        if (!valid)
            throw std::runtime_error("Unexpected multiboot transaction");
    }

    struct simulated_gba : link
    {
        size_t size = 448;
        size_t n = 0;
        result fault = result::success;
        bool waited = false;

        void pause_ms(unsigned ms) override
        {
            if (ms >= 63)
                waited = true;
        }

        uint16_t exchange(uint32_t word) override
        {
            const size_t i = n++;
            if (i < 15)
            {
                check(word == 0x6202);
                return fault == result::waiting ? 0xFFFF : 0x7202;
            }
            if (i == 15)
            {
                check(word == 0x6102);
                return 0x7202;
            }
            if (i < 112)
            {
                const unsigned pos = 2 * (i - 16);
                check(word == pos + ((pos + 1) << 8));
                return fault == result::header_error ? 0 : ((112 - i) << 8) | 2;
            }
            switch (i)
            {
                case 112:
                    check(word == 0x6200);
                    return 2;
                case 113:
                    check(word == 0x6202);
                    return 0x7202;
                case 114:
                case 115:
                    check(word == 0x63D1);
                    return i == 114 ? 0x7202 : 0x73C5;
                case 116:
                    check(word == 0x64D4);
                    return fault == result::handshake_error ? 0 : 0x73C5;
                case 117:
                    // Length excludes the 0xC0-byte header: 448 -> 0x0C, 256 KiB -> 0xFF9C.
                    check(waited && word == (size == 448 ? 0x0Cu : 0xFF9Cu));
                    return 0x7395;
            }

            // Known vectors for bytes 00..FF repeated, client C5, length reply 95.
            const size_t pos = 192 + (i - 118) * 4;
            if (pos < size)
            {
                if (pos == 192)
                    check(word == 0xB088404B);
                if (pos == 196)
                    check(word == 0x656BA8BA);
                if (pos == size - 4)
                    check(word == (size == 448 ? 0xFDC0DF86 : 0x8ED43D66));
                return fault == result::transfer_error ? 0 : static_cast<uint16_t>(pos);
            }
            if (fault == result::crc_timeout || pos == size)
            {
                check(word == 0x65);
                return 0x74;
            }
            if (pos == size + 4 || pos == size + 8)
            {
                check(word == (pos == size + 4 ? 0x65u : 0x66u));
                return 0x75;
            }
            check(pos == size + 12 && word == (size == 448 ? 0x6A3Du : 0x437Fu));
            return fault == result::crc_error ? 0 : word;
        }
    };
}

int main()
{
    std::vector<uint8_t> image(0x40000);
    for (size_t i = 0; i < image.size(); ++i)
        image[i] = static_cast<uint8_t>(i);

    simulated_gba gba;
    for (size_t size : {0, 432, 449, 0x40010})
        check(send(gba, image.data(), size) == result::invalid_image);
    check(gba.n == 0);

    for (result fault : {result::waiting,
                         result::header_error,
                         result::handshake_error,
                         result::transfer_error,
                         result::crc_error,
                         result::crc_timeout,
                         result::success})
    {
        gba = {};
        gba.fault = fault;
        check(send(gba, image.data(), gba.size) == fault);
    }

    gba = {};
    gba.size = image.size();
    check(send(gba, image.data(), gba.size) == result::success);
    std::cout << "Multiboot handshake, image, offset wrap, CRC and failure cases passed\n";
}
