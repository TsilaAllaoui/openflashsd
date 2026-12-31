#ifndef CART_READER_H
#define CART_READER_H

#include <cstdint>

#include "bn_optional.h"

#include "save_infos.h"

namespace openflash
{
    namespace gba
    {
        // Reads the cartridge in the GBA slot. Nothing here changes the ROM or the saved game.
        namespace cart_reader
        {
            constexpr uint32_t max_rom_size = 32 * 1024 * 1024;

            enum class save_chip
            {
                FLASH,
                SRAM,
                MISSING
            };

            // offset and size must be even.
            void read_rom(uint32_t offset, uint8_t *output, int size);
            // The ROM is directly readable, so it can be sent without copying it first.
            const uint8_t *rom_data(uint32_t offset);

            // The ROM does not state its size. It is found from where its data ends or repeats.
            uint32_t find_rom_size();

            // Looks for the save library name that games embed in their ROM, in [start, end).
            // EEPROM games are reported as EEPROM_8K, see find_eeprom_type().
            bn::optional<save_type> find_save_type(uint32_t start, uint32_t end);

            // The ROM names the EEPROM library but not the chip size.
            save_type find_eeprom_type();

            // Tells a real flash chip from an SRAM chip in a patched cartridge.
            save_chip find_flash_chip();

            // 0 for NONE and UNKNOWN.
            uint32_t save_size(save_type type);

            // For EEPROM, offset and size must be multiples of 8.
            void read_save(save_type type, uint32_t offset, uint8_t *output, int size);
        }
    }
}

#endif // CART_READER_H
