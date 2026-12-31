#ifndef MULTI_CART_H
#define MULTI_CART_H

#include <cstdint>

#include "cart_layout.h"
#include "flash_chip.h"

namespace openflash
{
    namespace gba
    {
        // A cartridge with the menu of GBABR and several games, see cart_layout.h. This part knows the
        // game list and the state of the cartridge. The order of the steps is in process_info_api.
        namespace multi_cart
        {
            enum class state
            {
                NOT_FOUND,
                READY,
                DAMAGED,
                UNFINISHED // GBABR has to finish an operation first
            };

            // Reads the game list and finds the game that was played last. Only reads the first bank, so
            // it can be used on any cartridge.
            state load();
            const cart_layout::config &get_list(); // Only valid when the state is READY
            const cart_layout::owner_record &get_owner(); // Key and generation are 0 without a game

            // nullptr when no save has an owner, for example after a game without saves.
            const cart_layout::game *get_active_game();
            uint8_t get_active_class();

            // The chip for everything below. False when it does not fit to the format of the list.
            bool use(flash_chip &chip);

            // A session: get_mapper_bytes(), OPEN_CART, start(), then the work, finish(), CLOSE_CART.
            void get_mapper_bytes(uint8_t *bytes);
            // whole_chip = false when only the save memory is needed. This leaves the mapper alone, so
            // another process can follow. False when the GBA must be turned off first. finish() is
            // needed in any case.
            bool start(const uint8_t *bytes, bool whole_chip);
            bool started();
            bool finish();

            // The FRAM as games see it. Write after finish(). Writing checks the result.
            void read_save(uint32_t offset, uint8_t *data, int size);
            bool write_save(uint32_t offset, const uint8_t *data, int size);

            enum class backup_content
            {
                LIST,  // The game list and the FRAM, which holds the save of the last game
                SAVES, // Also the saves of all games
                CHIP   // Everything
            };

            // Content of a backup file, see backup_header. Returns its size. Offsets and sizes must be
            // multiples of 4. Read it in ascending order, repeating a part is allowed.
            // game_key: for LIST, also store the save of this game when it is not in the FRAM.
            uint32_t prepare_backup(backup_content content, uint32_t game_key = 0);
            void read_backup(uint32_t offset, uint8_t *data, int size);

            // Second opinions about what the ESP32 wants to write, see cart_plan.h.
            bool is_free(uint32_t address, uint32_t size);
            bool adds_one_game(const cart_layout::config &new_list);
            int removed_game(const cart_layout::config &new_list); // Its index, -1 when more has changed
        }
    }
}

#endif // MULTI_CART_H
