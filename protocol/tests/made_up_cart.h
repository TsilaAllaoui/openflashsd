// A small multi-game cartridge in the format of GBABR, for the tests of the GBA and of the ESP32.
#pragma once

#include <cstring>
#include <string>
#include <vector>

#include "cart_layout.h"

namespace made_up_cart
{
    using namespace openflash::cart_layout;

    struct cart
    {
        std::vector<uint8_t> chip = std::vector<uint8_t>(chip_size, 0xFF);
        std::vector<uint8_t> fram = std::vector<uint8_t>(fram_size);
        config list = {};
        name_table names = {};

        // After changes to the list or the names.
        void write_menu()
        {
            list.saves.guard = map_guard(list.saves);
            std::memcpy(&chip[config_offset], &list, sizeof(list));
            std::memcpy(&chip[names_offset], &names, sizeof(names));
        }

        void add_game(const char *title,
                      uint32_t code,
                      uint8_t first_block,
                      uint8_t blocks,
                      uint8_t save_class,
                      uint8_t vault)
        {
            game &entry = list.games[list.count];
            entry.code = code;
            entry.size = blocks * block_size;
            entry.first_block = first_block;
            entry.blocks = blocks;
            std::memcpy(entry.title, title, std::strlen(title));

            // A pattern that is different in every game.
            for (uint32_t i = 0; i < entry.size; ++i)
                chip[first_block * block_size + i] = static_cast<uint8_t>(i * 7 + (i >> 9) + first_block);

            std::memcpy(&chip[first_block * block_size + 0xAC], &code, sizeof(code));
            names.names[list.count].tag = save_key(entry);
            std::memcpy(names.names[list.count].text, title, std::strlen(title));
            list.saves.save_class[list.count] = save_class;
            list.saves.vault[list.count] = vault;
            ++list.count;

            if (save_class == class_none)
                return;

            const vault_record record = new_vault(entry, save_class);
            std::memcpy(&chip[vault * block_size], &record, sizeof(record));

            for (uint32_t i = sector_size; i < 2 * sector_size; ++i)
                chip[vault * block_size + i] = static_cast<uint8_t>(i * 5 + vault);
        }

        void add_owner(int number, uint32_t generation, int game_index)
        {
            uint32_t words[8] =
                {0x31524F53, generation, save_key(list.games[game_index]), 0, owner_active, 0, 0, 0x37A51C92};

            for (int i = 0; i < 7; ++i)
                words[7] ^= words[i];

            std::memcpy(&chip[owner_log_offset + number * sizeof(owner_record)], words, sizeof(words));
        }

        // Three games in two banks. The save of the second one is in the FRAM.
        cart()
        {
            for (uint32_t i = 0; i < sector_size; ++i)
                chip[i] = static_cast<uint8_t>(i * 3 + (i >> 8));

            for (uint32_t i = 0; i < fram_size; ++i)
                fram[i] = static_cast<uint8_t>(i * 11 + (i >> 7));

            list.magic = config_magic;
            list.version = 4;
            list.bytes = sizeof(list);
            list.mapper_address = 0x0E000000;
            list.bank_shift = 4;
            list.blocks_per_bank = blocks_per_bank;
            list.banks = 4;
            list.layout_mode = 0xC1;

            for (int i = 0; i < 4; ++i)
                list.mapper_offsets[i] = static_cast<uint8_t>(i + 2);

            save_map &saves = list.saves;
            saves.magic = 0x3156534D;
            saves.version = 1;
            saves.bytes = sizeof(saves);
            saves.window_address = 0x0E000000;
            saves.window_size = fram_size / 2;
            saves.total_size = fram_size;
            saves.selector_address = 0x09000000;
            saves.bank_count = 2;
            saves.flags = 0x11;
            std::memset(saves.vault, 0xFF, sizeof(saves.vault));

            names.magic = names_magic;
            names.version = names_version;
            names.bytes = sizeof(names);

            add_game("FIRST", 0x45434241, 8, 8, class_sram, 254);
            add_game("SECOND", 0x45464544, 64, 4, class_flash_128k, 253);
            add_game("THIRD", 0x45494847, 16, 2, class_none, 0xFF);
            add_owner(0, 1, 0);
            add_owner(1, 2, 1);
            write_menu();
        }
    };
}
