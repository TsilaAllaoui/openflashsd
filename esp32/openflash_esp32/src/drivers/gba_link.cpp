#include <Arduino.h>
#include <esp_cpu.h>
#include <soc/gpio_reg.h>
#include <soc/gpio_sig_map.h>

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

        // In CPU cycles. The register access and the wait loop make every phase a little longer.
        struct timing
        {
            uint32_t low;  // Clock low, the GBA changes SO at its start
            uint32_t high; // Clock high, the GBA reads SI at its start
            uint32_t gap;  // Between two words, for the GBA to store one and prepare the next
        };

        // The GBA empties its UART and changes mode in less than 0.7 ms.
        constexpr unsigned mode_change_us = 1200;

        // Time for the last stray bytes to leave the UART hardware.
        constexpr unsigned uart_settle_us = 1000;

        // Starts counting after the clock edge. An interrupt can then only make a phase longer. Do not
        // subtract lost time from the next phase: after an interrupt between two edges that phase
        // would be too short and the bit would be read before the GBA has put it on the cable.
        inline void __attribute__((always_inline)) wait_cycles(uint32_t cycles)
        {
            const uint32_t start = esp_cpu_get_cycle_count();
            while (esp_cpu_get_cycle_count() - start < cycles)
            {
            }
        }

        // Direct register access because digitalWrite is too slow here. An interrupt can only
        // make one clock phase longer, which the GBA does not mind.
        void IRAM_ATTR __attribute__((noinline)) read_words(uint32_t *words, size_t count, timing time)
        {
            for (size_t i = 0; i < count; ++i)
            {
                uint32_t word = 0;

                for (int bit = 0; bit < 32; ++bit)
                {
                    // The GBA puts a bit on SO at the falling edge. Read it before the rising edge:
                    // the 32nd one ends the transfer and SO goes back to its idle level.
                    REG_WRITE(GPIO_OUT_W1TC_REG, 1u << PIN_SC);
                    wait_cycles(time.low);
                    word = (word << 1) | ((REG_READ(GPIO_IN_REG) >> PIN_SO) & 1);
                    REG_WRITE(GPIO_OUT_W1TS_REG, 1u << PIN_SC);
                    wait_cycles(time.high);
                }

                words[i] = word;
                wait_cycles(time.gap);
            }
        }

        void IRAM_ATTR __attribute__((noinline)) write_words(const uint32_t *words, size_t count, timing time)
        {
            for (size_t i = 0; i < count; ++i)
            {
                const uint32_t word = words[i];

                for (int bit = 31; bit >= 0; --bit)
                {
                    // The GBA reads SI at the rising edge.
                    REG_WRITE((word >> bit) & 1 ? GPIO_OUT_W1TS_REG : GPIO_OUT_W1TC_REG, 1u << PIN_SI);
                    REG_WRITE(GPIO_OUT_W1TC_REG, 1u << PIN_SC);
                    wait_cycles(time.low);
                    REG_WRITE(GPIO_OUT_W1TS_REG, 1u << PIN_SC);
                    wait_cycles(time.high);
                }

                wait_cycles(time.gap);
            }
        }

        timing get_timing(unsigned clock_khz, bool reading)
        {
            const uint32_t cycles_per_us = getCpuFrequencyMhz();
            const auto from_ns = [cycles_per_us](uint32_t ns) { return ns * cycles_per_us / 1000; };

            // Leaves out the time that the loop itself needs. Reading keeps its long low phase, because
            // the bit from the GBA has to arrive during it.
            if (clock_khz > 1500)
                return reading ? timing{from_ns(250), from_ns(150), from_ns(3000)}
                               : timing{from_ns(175), from_ns(175), from_ns(3500)};

            // The fastest timing of the earlier versions, about 100 KB/s on a real GBA.
            if (clock_khz > 1000)
                return {from_ns(250), from_ns(250), from_ns(4000)};

            const uint32_t half_period = from_ns(500'000 / clock_khz);
            return {half_period, half_period, from_ns(8000)};
        }

        void take_clock()
        {
            // The clock idles high. Set the level first so that taking over the pin makes no edge.
            REG_WRITE(GPIO_OUT_W1TS_REG, 1u << PIN_SC);
            pinMode(PIN_SC, OUTPUT);
            delayMicroseconds(mode_change_us);
        }

        void release_clock()
        {
            pinMode(PIN_SC, INPUT_PULLUP);

            // The UART was still listening to SO and took the data for bytes. Drop them once the
            // GBA is back in UART mode.
            delayMicroseconds(uart_settle_us);
            while (Serial1.available() > 0)
                Serial1.read();
        }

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

    void gba_fast_link::receive(uint32_t *words, size_t count, unsigned clock_khz)
    {
        take_clock();
        read_words(words, count, get_timing(clock_khz, true));
        release_clock();
    }

    void gba_fast_link::send(const uint32_t *words, size_t count, unsigned clock_khz)
    {
        // SI belongs to the UART. Connect the pin to its GPIO register for this block only. pinMode
        // would shut the UART down instead.
        constexpr uint32_t routing_register = GPIO_FUNC0_OUT_SEL_CFG_REG + 4 * PIN_SI;
        const uint32_t uart_routing = REG_READ(routing_register);

        REG_WRITE(GPIO_OUT_W1TS_REG, 1u << PIN_SI);
        REG_WRITE(GPIO_ENABLE_W1TS_REG, 1u << PIN_SI);
        REG_WRITE(routing_register, SIG_GPIO_OUT_IDX);

        take_clock();
        write_words(words, count, get_timing(clock_khz, false));

        // High is the idle level of both the pin and the UART.
        REG_WRITE(GPIO_OUT_W1TS_REG, 1u << PIN_SI);
        REG_WRITE(routing_register, uart_routing);
        release_clock();
    }
}
