// Replaces gba/include/cart_bus.h in the host tests: the cartridge is a GBAVirtualCart.
#pragma once

#include <cstdint>

#include <gbavirtualcart/gbavc.h>

namespace openflash::gba::cart_bus
{
    inline gbavc_cart *cart = nullptr;

    // Faults of real cartridges, set by a test.
    inline bool swallow_zeros = false;       // Zeros are lost at two known addresses
    inline bool large_writes_alias = false;  // The upper half of a 64-byte write lands on the lower half
    inline bool partial_writes_fail = false; // Writes of 2 to 15 half-words report an error
    inline int failing_write = 0;            // Number of the write that reports an error, 1 is the next

    // Follows the write buffer command: command, number of half-words - 1, data, confirm.
    inline bool count_expected = false;
    inline int write_size = 0;
    inline int words_left = 0;
    inline int write_count = 0;
    inline int partial_writes = 0;
    inline bool dropped = false;
    inline bool error_pending = false;

    inline uint16_t read(uint32_t offset)
    {
        const uint16_t value = gbavc_read_rom16(cart, 0x08000000 + offset);

        if (error_pending && value == 0x80)
        {
            error_pending = false;
            return 0xB0;
        }

        return value;
    }

    inline uint32_t read32(uint32_t offset)
    {
        return read(offset) | static_cast<uint32_t>(read(offset + 2)) << 16;
    }

    inline void write(uint32_t offset, uint16_t value)
    {
        const uint32_t suffix = offset & 0xFFFF;

        if (count_expected)
        {
            count_expected = false;
            write_size = words_left = value + 1;
            ++write_count;

            const bool partial = write_size > 1 && write_size < 16;
            partial_writes += partial;
            dropped = (partial && partial_writes_fail) || (failing_write > 0 && --failing_write == 0);
        }
        else if (words_left > 0)
        {
            const int index = write_size - words_left--;

            if (dropped || (swallow_zeros && value == 0 && (suffix == 0xFEFE || suffix == 0xFFFE)))
                value = 0xFFFF;

            if (large_writes_alias && index >= 16)
                offset -= 32;
        }
        else
        {
            count_expected = value == 0xE8;

            if (value == 0xD0 && dropped)
            {
                dropped = false;
                error_pending = true;
            }
        }

        gbavc_write_rom16(cart, 0x08000000 + offset, value);
    }

    inline uint8_t read_save(uint32_t offset)
    {
        return gbavc_read_sram8(cart, 0x0E000000 + offset);
    }

    inline void write_save(uint32_t offset, uint8_t value)
    {
        gbavc_runtime_state state;

        // The mapper of the S29GL01GS uses these bytes, but a real cartridge also stores them.
        if (offset >= 2 && offset <= 5 && gbavc_runtime_state_get(cart, &state) && !state.mapper_locked
            && gbavc_fram_size(cart) == 128 * 1024)
            gbavc_fram_data(cart)[state.fram_bank * 64 * 1024 + offset] = value;

        gbavc_write_sram8(cart, 0x0E000000 + offset, value);
    }

    inline void settle()
    {
    }

    struct slow_access
    {
        slow_access()
        {
        }
    };

    struct no_interrupts
    {
        no_interrupts()
        {
        }
    };
}
