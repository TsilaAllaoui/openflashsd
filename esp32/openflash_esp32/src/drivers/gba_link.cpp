#include <Arduino.h>

#include "gba_link.h"
#include "../constants.h"
#include "../multiboot.h"

namespace openflash::esp32
{
    namespace
    {
        // Keep the hardware SPI controller dedicated to the SD card. The GBA
        // shifts MSB first, clock idle high, data sampled on rising edges.
        class gba_link final : public multiboot::link
        {
        public:
            uint32_t last_sent = 0;
            uint16_t last_reply = 0;
            unsigned exchanges = 0;

            uint16_t exchange(uint32_t word) override
            {
                uint16_t reply = 0;
                for (int bit = 31; bit >= 0; --bit)
                {
                    digitalWrite(PIN_SC, LOW);
                    digitalWrite(PIN_SI, (word >> bit) & 1);
                    delayMicroseconds(2);
                    digitalWrite(PIN_SC, HIGH);
                    if (bit >= 16)
                        reply = (reply << 1) | digitalRead(PIN_SO);
                    delayMicroseconds(2);
                }
                delayMicroseconds(40);
                ++exchanges;
                last_sent = word;
                last_reply = reply;
                return reply;
            }

            void pause_ms(unsigned ms) override
            {
                delay(ms);
            }
        };

        const char *describe(multiboot::result status)
        {
            using multiboot::result;
            switch (status)
            {
                case result::waiting:
                    return "Waiting for GBA (hold START + SELECT at power-on)";
                case result::invalid_image:
                    return "Invalid image size";
                case result::header_error:
                    return "Header rejected";
                case result::handshake_error:
                    return "Handshake failed";
                case result::transfer_error:
                    return "Unexpected transfer offset";
                case result::crc_timeout:
                    return "CRC timeout";
                case result::crc_error:
                    return "CRC mismatch";
                case result::success:
                    return "CRC OK";
            }
            return "Unknown error";
        }
    }

    void boot_gba(const uint8_t *image, size_t size)
    {
        pinMode(PIN_SO, INPUT_PULLUP);
        pinMode(PIN_SD, INPUT_PULLDOWN);
        pinMode(PIN_SI, OUTPUT);
        digitalWrite(PIN_SI, HIGH);
        pinMode(PIN_SC, OUTPUT);
        digitalWrite(PIN_SC, HIGH);

        gba_link cable;
        Serial.printf("Multiboot: %u bytes\n", static_cast<unsigned>(size));
        unsigned polls = 0;
        while (true)
        {
            cable.exchanges = 0;
            const auto status = multiboot::send(cable, image, size);
            if (status != multiboot::result::waiting || polls++ % 50 == 0)
                Serial.printf("Multiboot: %s (exchange %u, sent %08lX, reply %04X)\n",
                              describe(status),
                              cable.exchanges,
                              static_cast<unsigned long>(cable.last_sent),
                              cable.last_reply);
            if (status == multiboot::result::success)
                break;
            delay(status == multiboot::result::waiting ? 40 : 500);
        }

        // Release the clock before the GBA starts using the port as a UART.
        pinMode(PIN_SC, INPUT);
        pinMode(PIN_SD, INPUT);
        digitalWrite(PIN_SI, HIGH);
    }
}
