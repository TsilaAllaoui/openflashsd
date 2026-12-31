#ifndef CART_LAYOUT_H
#define CART_LAYOUT_H

#include <cstddef>
#include <cstdint>

namespace openflash
{
    // Format of multi-game cartridges made by GBABR on the S29GL01GS, and of their backup files.
    // Both sides use it: the GBA to find the active game and to check what may be written, the
    // ESP32 to plan changes. GBABR and its cartridge menu must keep accepting every byte.
    namespace cart_layout
    {
        constexpr uint32_t chip_size = 128 * 1024 * 1024;
        constexpr uint32_t bank_size = 32 * 1024 * 1024; // What the GBA sees at once
        constexpr uint32_t block_size = 512 * 1024;      // Unit of games and vaults
        constexpr uint32_t sector_size = 128 * 1024;     // Smallest part that can be erased
        constexpr int block_count = chip_size / block_size;
        constexpr int blocks_per_bank = bank_size / block_size;
        constexpr uint32_t fram_size = 128 * 1024;

        // Block 0: the menu with the game list in its first sector, then the owner log.
        constexpr uint32_t config_offset = 0x180;
        constexpr uint32_t names_offset = 0x1F000;
        constexpr uint32_t owner_log_offset = 0x20000;

        constexpr int max_games = 32;
        constexpr int title_size = 12;
        constexpr uint32_t config_magic = 0x324D4247; // GBM2

        // How the save of a game is stored. RAW: the whole FRAM, for games with an unknown save type.
        constexpr uint8_t class_none = 0;
        constexpr uint8_t class_sram = 1;
        constexpr uint8_t class_eeprom_512b = 2;
        constexpr uint8_t class_eeprom_8k = 3;
        constexpr uint8_t class_flash_64k = 4;
        constexpr uint8_t class_flash_128k = 5;
        constexpr uint8_t class_raw = 0xFE;

        struct __attribute__((packed)) game
        {
            uint32_t code;
            uint32_t size;
            uint8_t first_block;
            uint8_t blocks; // Power of two
            char title[title_size];
        };

        struct __attribute__((packed)) save_map
        {
            uint32_t magic;
            uint16_t version;
            uint16_t bytes;
            uint32_t window_address;
            uint32_t window_size;
            uint32_t total_size;
            uint32_t selector_address;
            uint16_t selector_fixed_value;
            uint8_t selector_mask;
            uint8_t selector_shift;
            uint8_t selector_width;
            uint8_t bank_count;
            uint8_t restore_bank;
            uint8_t flags;
            uint8_t save_class[max_games];
            uint8_t vault[max_games]; // 0xFF for games without a save
            uint32_t guard;
        };

        // Blocks of removed games. All zeros until the first game was removed.
        struct __attribute__((packed)) reclaimed_map
        {
            uint32_t magic;
            uint32_t blocks[block_count / 32]; // One bit for each block
            uint32_t guard;
        };

        struct __attribute__((packed)) config
        {
            uint32_t magic;
            uint16_t version;
            uint16_t bytes;
            uint32_t mapper_address;
            uint8_t mapper_offsets[4];
            uint32_t resident_entry;
            uint8_t count;
            uint8_t bank_shift;
            uint8_t bank_mask;
            uint8_t blocks_per_bank;
            uint8_t banks;
            uint8_t layout_mode;
            uint8_t short_names_magic;
            uint8_t reserved;
            game games[max_games];
            uint8_t pending[32];   // An operation of GBABR that did not finish
            reclaimed_map reclaimed;
            save_map saves;
            uint8_t short_names[max_games][3]; // Characters 12 to 14 of the title
            uint8_t short_name_tags[16];       // 4 bits for each game
            uint8_t unused[8];
        };

        struct __attribute__((packed)) long_name
        {
            uint32_t tag;
            char text[48];
        };

        constexpr uint32_t names_magic = 0x314E444D; // MDN1
        constexpr uint16_t names_version = 1;

        struct __attribute__((packed)) name_table
        {
            uint32_t magic;
            uint16_t version;
            uint16_t bytes;
            long_name names[max_games];
        };

        // The newest valid record tells whose save is in the FRAM.
        struct __attribute__((packed)) owner_record
        {
            uint32_t magic;
            uint32_t generation;
            uint32_t key;
            uint32_t reserved0;
            uint8_t type;
            uint8_t reserved1[11];
            uint32_t guard;
        };

        constexpr uint8_t owner_active = 1;
        constexpr uint8_t owner_none = 2; // The FRAM belongs to no game
        constexpr int owner_record_count = sector_size / sizeof(owner_record);

        // Journal in the first sector of a vault. The other three sectors hold the last saves.
        struct __attribute__((packed)) vault_record
        {
            uint32_t magic;
            uint32_t generation;
            uint32_t key;
            uint32_t tag;
            uint32_t crc32;
            uint32_t bytes;
            uint8_t type;
            uint8_t slot;
            uint8_t save_class;
            uint8_t reserved;
            uint32_t guard;
        };

        static_assert(sizeof(game) == 22 && sizeof(save_map) == 100 && sizeof(reclaimed_map) == 40
                      && sizeof(config) == 0x400);
        static_assert(sizeof(name_table) == 8 + 52 * max_games);
        static_assert(sizeof(owner_record) == 32 && sizeof(vault_record) == 32);

        enum class check
        {
            OK,
            NOT_FOUND, // No game list
            DAMAGED,   // Not consistent, or an unknown format
            PENDING    // GBABR has to finish an operation first
        };

        check check_config(const config &layout);

        // The name table is the last part of the first sector, and GBABR always writes one. When its end
        // is missing, writing the sector was interrupted. The list can be fine then, but not the menu.
        // Needs the first and the last names_edge_size bytes of the table.
        constexpr uint32_t names_edge_size = 8;
        constexpr uint32_t names_end_offset = names_offset + sizeof(name_table) - names_edge_size;
        bool menu_complete(const uint8_t *names_start, const uint8_t *names_end);

        bool is_owner_record(const owner_record &record);

        // Identifies the save of a game. Covers its code, position and title, which may never change.
        uint32_t save_key(const game &entry);
        uint32_t save_size(uint8_t save_class); // 0 for class_none and unknown ones

        // True for block 0, games and vaults.
        bool block_used(const config &layout, int block);

        // Where a new game goes. The mapper only shows powers of two blocks.
        struct place
        {
            int first_block; // 0 when there is no space
            int vault;       // 0xFF for games without a save
        };

        int blocks_for(uint32_t game_size);
        place find_place(const config &layout, int blocks, bool with_vault);
        int largest_free_place(const config &layout); // In blocks
        int free_blocks(const config &layout);

        // For changes to the game list.
        uint32_t map_guard(const save_map &map);
        vault_record new_vault(const game &entry, uint8_t save_class);

        // Backup file: header, samples, FRAM, the blocks in ascending order, checksum of all of it.
        // The samples hold the start of every block of the chip. They show which games are really
        // there, also when the game list is lost.
        constexpr uint32_t backup_magic = 0x4243464F; // OFCB
        constexpr uint16_t backup_version = 1;
        constexpr uint32_t sample_size = 0xC0;

        struct __attribute__((packed)) backup_header
        {
            uint32_t magic;
            uint16_t version;
            uint16_t bytes;
            uint32_t file_size;
            uint32_t owner_key;
            uint32_t owner_generation;
            uint8_t blocks[block_count / 8]; // One bit for each stored block
            uint8_t reserved[12];
        };

        static_assert(sizeof(backup_header) == 64);

        constexpr uint32_t samples_offset = sizeof(backup_header);
        constexpr uint32_t fram_offset = samples_offset + block_count * sample_size;
        constexpr uint32_t blocks_offset = fram_offset + fram_size;
        constexpr uint32_t trailer_size = 8;

        inline bool has_block(const backup_header &header, int block)
        {
            return header.blocks[block / 8] & (1 << (block % 8));
        }

        uint32_t backup_size(const backup_header &header);

        // Position of a block in the file, 0 when it is not stored.
        uint32_t backup_block_offset(const backup_header &header, int block);

        // The GBA asks for this name. The ESP32 replaces it by a numbered one.
        constexpr char backup_folder[] = "/backup/cart";
        constexpr char backup_path[] = "/backup/cart/cart.ofc";

        // Addresses of the FRAM in PLAN_CART. They follow after the chip.
        constexpr uint32_t fram_address = chip_size;
    }
}

#endif // CART_LAYOUT_H
