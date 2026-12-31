#ifndef CART_BACKUP_H
#define CART_BACKUP_H

#include <cstdint>
#include <string>

#include "cart_layout.h"
#include "file_reader.h"

namespace openflash
{
    namespace esp32
    {
        // One backup file of a multi-game cartridge, see backup_header.
        class cart_backup
        {
        public:
            enum class state
            {
                CHECKING,
                GOOD,
                DAMAGED,
                READ_ERROR
            };

        private:
            file_reader &_reader;
            std::string _path;
            cart_layout::backup_header _header = {};

            // Checksum of the part that was checked already.
            uint32_t _checked = 0;
            uint32_t _sum = 0;
            uint32_t _sum_of_sums = 0;

            bool read_file(uint32_t offset, void *data, uint32_t size);

        public:
            explicit cart_backup(file_reader &reader);

            // False when the header is damaged. The content needs check_part().
            bool open(const std::string &path);
            const std::string &path() const;
            const cart_layout::backup_header &header() const;

            // Checks the next part of the content. Call it until the state is no longer CHECKING.
            state check_part();

            // Also checks that the menu around the list is complete.
            cart_layout::check read_list(cart_layout::config &list);
            bool read_names(cart_layout::name_table &names);
            bool holds_saves(const cart_layout::config &list) const; // Of all games, not only of the last one

            // Content of the cartridge, also of the FRAM. False when it is not part of this backup.
            bool read(uint32_t address, uint8_t *data, uint32_t size);

            // The start of every block is known, also of those that are not stored.
            bool read_sample(int block, uint8_t *sample);
            bool read_game_code(int block, uint32_t &code);

            // Shows that the list, the chip and the way it was read belong together.
            bool holds_game(const cart_layout::game &entry);
            bool holds_vault(const cart_layout::game &entry, uint8_t save_class, int vault);
        };
    }
}

#endif // CART_BACKUP_H
