#ifndef CART_LIST_H
#define CART_LIST_H

#include <cstdint>
#include <string>

#include "cart_layout.h"

namespace openflash
{
    namespace esp32
    {
        // The game list of a multi-game cartridge and the names in its menu. All changes are made here,
        // so that GBABR and the menu of the cartridge accept the result.
        struct cart_list
        {
            cart_layout::config layout = {};
            cart_layout::name_table names = {};

            struct new_game
            {
                std::string file_name;
                uint32_t code;
                uint32_t size;
                uint8_t save_class;
            };

            // Index of a game that is the same one as entry, -1 when there is none.
            int find(const cart_layout::game &entry) const;

            cart_layout::game make_entry(const new_game &game) const; // Without a place
            void add(const new_game &game, const cart_layout::place &place);
            void remove(int index);

        private:
            void set_title(int index, const std::string &file_name);
            void set_long_name(int index, const std::string &file_name);
            void set_default_name(int index);
            void repair_names();
            uint8_t get_short_name_tag(int index) const;
            void set_short_name_tag(int index, uint8_t tag);
            void set_reclaimed(int first_block, int blocks, bool reclaimed);
        };

        // For the terminal.
        std::string title_of(const cart_layout::game &entry);
        std::string code_text(uint32_t code); // Like AGBE, or a number when these are no letters
        const char *save_class_text(uint8_t save_class);
    }
}

#endif // CART_LIST_H
