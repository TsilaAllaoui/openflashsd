#ifndef CART_BUS_H
#define CART_BUS_H

#include <cstdint>

namespace openflash
{
    namespace gba
    {
        // Direct access to the cartridge, for flash chip commands. Offsets are in bytes from the
        // start of the ROM. The host tests replace this file with a virtual cartridge.
        namespace cart_bus
        {
            __attribute__((always_inline)) inline uint16_t read(uint32_t offset)
            {
                return *reinterpret_cast<const volatile uint16_t *>(0x08000000 + offset);
            }

            __attribute__((always_inline)) inline uint32_t read32(uint32_t offset)
            {
                return *reinterpret_cast<const volatile uint32_t *>(0x08000000 + offset);
            }

            __attribute__((always_inline)) inline void write(uint32_t offset, uint16_t value)
            {
                *reinterpret_cast<volatile uint16_t *>(0x08000000 + offset) = value;
            }

            // The save memory only takes single bytes.
            __attribute__((always_inline)) inline uint8_t read_save(uint32_t offset)
            {
                return *reinterpret_cast<const volatile uint8_t *>(0x0E000000 + offset);
            }

            __attribute__((always_inline)) inline void write_save(uint32_t offset, uint8_t value)
            {
                *reinterpret_cast<volatile uint8_t *>(0x0E000000 + offset) = value;
            }

            // About 20 us, for the chip to change mode.
            __attribute__((always_inline)) inline void settle()
            {
                for (int i = 0; i < 40; ++i)
                    static_cast<void>(*reinterpret_cast<const volatile uint16_t *>(0x04000006));
            }

            // Commands need the slowest cartridge timing. The old timing comes back at the end of
            // the scope.
            class slow_access
            {
            private:
                static constexpr uint32_t wait_control = 0x04000204;
                uint16_t _old_timing;

            public:
                __attribute__((always_inline)) slow_access() :
                    _old_timing(*reinterpret_cast<volatile uint16_t *>(wait_control))
                {
                    *reinterpret_cast<volatile uint16_t *>(wait_control) = 0x000F;
                }

                __attribute__((always_inline)) ~slow_access()
                {
                    *reinterpret_cast<volatile uint16_t *>(wait_control) = _old_timing;
                }

                slow_access(const slow_access &) = delete;
                slow_access &operator=(const slow_access &) = delete;
            };

            // For commands that must not be interrupted, not even by another cartridge access.
            class no_interrupts
            {
            private:
                static constexpr uint32_t master_enable = 0x04000208;
                uint16_t _old_value;

            public:
                __attribute__((always_inline)) no_interrupts() :
                    _old_value(*reinterpret_cast<volatile uint16_t *>(master_enable))
                {
                    *reinterpret_cast<volatile uint16_t *>(master_enable) = 0;
                }

                __attribute__((always_inline)) ~no_interrupts()
                {
                    *reinterpret_cast<volatile uint16_t *>(master_enable) = _old_value;
                }

                no_interrupts(const no_interrupts &) = delete;
                no_interrupts &operator=(const no_interrupts &) = delete;
            };
        }
    }
}

#endif // CART_BUS_H
