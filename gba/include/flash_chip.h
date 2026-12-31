#ifndef FLASH_CHIP_H
#define FLASH_CHIP_H

#include <cstdint>

#include "bn_common.h"

namespace openflash
{
    namespace gba
    {
        enum class erase_status
        {
            BUSY,
            DONE,
            FAILED
        };

        // Smallest part of the chip that can be erased, as [start, end).
        struct flash_block
        {
            uint32_t start;
            uint32_t end;
        };

        // Why the last program() or erase failed.
        struct flash_error
        {
            uint32_t offset;
            uint16_t status; // 0 when the chip stopped answering
            uint16_t wanted;
            uint16_t actual;
        };

        struct flash_chip_info
        {
            uint32_t size;

            // For games that save inside this chip, see libgbasave. The save code runs from one bank
            // while it writes to another one. 0 when the chip or libgbasave does not support that.
            uint32_t save_block_size;
            uint32_t bank_size;
        };

        class multi_game_chip;

        // One kind of flashable cartridge. To support another one, write a class like m36_flash and
        // add it to flash_chips.cpp. Everything else works with this interface.
        //
        // All offsets count from the start of the chip.
        // The ROM is not readable during commands, so implementations must run from RAM.
        // Data must be aligned to 4 bytes, offsets and sizes must be multiples of 4.
        class flash_chip
        {
        public:
            virtual const flash_chip_info &info() const = 0;
            virtual flash_block find_block(uint32_t offset) const = 0;

            // Must be false for every other cartridge, and must not change its content.
            // Also returns to the fastest way of writing.
            virtual bool detect() = 0;

            // Makes this part of the chip readable and returns its offset in the ROM. The result is
            // valid until the next call. Larger chips than 32 MiB cannot show everything at once.
            virtual uint32_t map(uint32_t offset) = 0;

            // Erasing takes about a second, so start it and then ask for its status regularly.
            virtual bool start_erase(uint32_t offset) = 0;
            virtual erase_status get_erase_status(uint32_t offset) = 0;

            // The range must be blank and inside one block. Checks the result. After a failure the
            // block must be erased.
            virtual bool program(uint32_t offset, const uint32_t *data, int size) = 0;

            // Called after a failure, for cartridges that only work with a slower way of writing.
            virtual void use_safe_writes() = 0;

            virtual const flash_error &get_last_error() const = 0;

            // Not nullptr when several games with a menu fit on the cartridge. See multi_cart.h.
            virtual multi_game_chip *multi_game()
            {
                return nullptr;
            }

        protected:
            ~flash_chip() = default;
        };

        // A chip that is larger than what the GBA sees at once, with a mapper to choose the visible part
        // and FRAM for the save of the current game. The mapper is controlled by four bytes of the FRAM,
        // which must be put back at the end. Offsets in the FRAM go through all its banks.
        class multi_game_chip : public flash_chip
        {
        public:
            multi_game_chip *multi_game() final
            {
                return this;
            }

            // Position of the bytes that control the mapper.
            static constexpr uint32_t mapper_offset = 2;
            static constexpr int mapper_size = 4;

            // Before anything else than the first bank is used. False when the mapper does not react,
            // usually because it is locked. Call lock() then, too.
            virtual bool open() = 0;
            // Shows the first bank until the GBA is turned off, and puts the bytes of the FRAM back.
            // False when they are not there afterwards.
            virtual bool lock(const uint8_t *mapper_bytes) = 0;
            virtual bool is_locked() const = 0;

            virtual void read_fram(uint32_t offset, uint8_t *data, int size) = 0;
            virtual void write_fram(uint32_t offset, const uint8_t *data, int size) = 0; // After lock()

        protected:
            ~multi_game_chip() = default;
        };

        // The chip of the inserted cartridge, or nullptr when it is not supported.
        flash_chip *find_flash_chip();

        // The same, but nullptr for chips that hold only one game, and when the chip must not be used.
        multi_game_chip *find_multi_game_chip();

        // Flash commands make the ROM unreadable, so they must not run from it.
        bool running_from_cartridge();
    }
}

#endif // FLASH_CHIP_H
