#include "fast_link.h"
#include "fast_port.h"

namespace openflash
{
    namespace gba
    {
        namespace
        {
            volatile uint32_t &REG_SIODATA32 = *reinterpret_cast<volatile uint32_t *>(0x04000120);
            volatile uint16_t &REG_SIOCNT = *reinterpret_cast<volatile uint16_t *>(0x04000128);

            constexpr uint16_t SIO_BUSY = 1 << 7;
            constexpr uint16_t SIO_32_BITS = 1 << 12;

            // One check takes at least 8 CPU cycles, about 0.5 us.
            constexpr int word_timeout = 100'000; // At least 45 ms

            // The ESP32 reads the SD card before it sends the first word.
            constexpr int first_word_timeout = 500'000; // At least 230 ms

            // Nothing else may be read in this loop: the ESP32 sends the next word 3 us later.
            __attribute__((always_inline)) inline bool wait_for_word(int checks_left)
            {
                while (REG_SIOCNT & SIO_BUSY)
                    if (--checks_left == 0)
                        return false;

                return true;
            }
        }

        // Runs from fast RAM: the ESP32 only leaves a few microseconds between two words.
        bool shift_out_words(const uint32_t *words, int count)
        {
            uint32_t crc = fast_crc_start;
            uint32_t word = *words++;

            for (int i = 0; i <= count; ++i)
            {
                REG_SIODATA32 = word;
                REG_SIOCNT = SIO_32_BITS | SIO_BUSY;

                // Prepare the next word while the hardware sends this one.
                if (i < count)
                {
                    crc = update_fast_crc(crc, word);
                    word = i + 1 < count ? *words++ : crc;
                }

                if (!wait_for_word(word_timeout))
                    return false;
            }

            return true;
        }

        bool shift_in_words(uint32_t *words, int count)
        {
            uint32_t crc = fast_crc_start;
            REG_SIODATA32 = 0xFFFFFFFF;
            REG_SIOCNT = SIO_32_BITS | SIO_BUSY;

            for (int i = 0; i < count; ++i)
            {
                if (!wait_for_word(i == 0 ? first_word_timeout : word_timeout))
                    return false;

                // Get ready for the next word first, then store this one while the next arrives.
                const uint32_t word = REG_SIODATA32;
                REG_SIOCNT = SIO_32_BITS | SIO_BUSY;
                words[i] = word;
                crc = update_fast_crc(crc, word);
            }

            return wait_for_word(word_timeout) && REG_SIODATA32 == crc;
        }
    }
}
