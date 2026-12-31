#include "cart_backup.h"

#include <algorithm>
#include <cstring>

namespace openflash
{
    namespace esp32
    {
        using namespace cart_layout;

        namespace
        {
            // Checked before each answer to the GBA, like in save_patcher.
            constexpr uint32_t part_size = 256 * 1024;
            constexpr uint32_t read_size = 4 * 1024;

            constexpr uint32_t code_offset = 0xAC;
        }

        cart_backup::cart_backup(file_reader &reader) :
            _reader(reader)
        {
        }

        bool cart_backup::read_file(uint32_t offset, void *data, uint32_t size)
        {
            return _reader.read(_path, offset, data, size);
        }

        bool cart_backup::open(const std::string &path)
        {
            _path = path;
            _checked = 0;
            _sum = 0;
            _sum_of_sums = 0;

            // The file may be a new one with a name that was used before.
            _reader.forget();

            return _reader.use(path) && _reader.size() >= blocks_offset && read_file(0, &_header, sizeof(_header))
                   && _header.magic == backup_magic && _header.version == backup_version
                   && _header.bytes == sizeof(_header) && _header.file_size == _reader.size() && has_block(_header, 0)
                   && backup_size(_header) == _header.file_size;
        }

        const std::string &cart_backup::path() const
        {
            return _path;
        }

        const backup_header &cart_backup::header() const
        {
            return _header;
        }

        cart_backup::state cart_backup::check_part()
        {
            uint32_t words[read_size / 4];
            const uint32_t end = _header.file_size - trailer_size;
            const uint32_t part_end = std::min(end, _checked + part_size);

            while (_checked < part_end)
            {
                const uint32_t size = std::min(read_size, part_end - _checked);

                if (!read_file(_checked, words, size))
                    return state::READ_ERROR;

                for (uint32_t i = 0; i < size / 4; ++i)
                {
                    _sum += words[i];
                    _sum_of_sums += _sum;
                }

                _checked += size;
            }

            if (_checked < end)
                return state::CHECKING;

            if (!read_file(end, words, trailer_size))
                return state::READ_ERROR;

            return words[0] == _sum && words[1] == _sum_of_sums ? state::GOOD : state::DAMAGED;
        }

        check cart_backup::read_list(config &list)
        {
            uint8_t names_start[names_edge_size];
            uint8_t names_end[names_edge_size];

            if (!read(config_offset, reinterpret_cast<uint8_t *>(&list), sizeof(list))
                || !read(names_offset, names_start, sizeof(names_start))
                || !read(names_end_offset, names_end, sizeof(names_end)))
                return check::DAMAGED;

            const check result = check_config(list);
            return result == check::OK && !menu_complete(names_start, names_end) ? check::DAMAGED : result;
        }

        bool cart_backup::read_names(name_table &names)
        {
            return read(names_offset, reinterpret_cast<uint8_t *>(&names), sizeof(names));
        }

        bool cart_backup::holds_saves(const config &list) const
        {
            for (int i = 0; i < list.count; ++i)
                if (list.saves.save_class[i] != class_none && !has_block(_header, list.saves.vault[i]))
                    return false;

            return true;
        }

        bool cart_backup::read(uint32_t address, uint8_t *data, uint32_t size)
        {
            if (address >= fram_address)
                return size <= fram_size && address - fram_address <= fram_size - size
                       && read_file(fram_offset + (address - fram_address), data, size);

            const uint32_t start = backup_block_offset(_header, static_cast<int>(address / block_size));

            return start != 0 && size <= block_size && address % block_size <= block_size - size
                   && read_file(start + address % block_size, data, size);
        }

        bool cart_backup::read_sample(int block, uint8_t *sample)
        {
            return read_file(samples_offset + block * sample_size, sample, sample_size);
        }

        bool cart_backup::read_game_code(int block, uint32_t &code)
        {
            uint8_t sample[sample_size];

            if (!read_sample(block, sample))
                return false;

            std::memcpy(&code, sample + code_offset, sizeof(code));
            return true;
        }

        bool cart_backup::holds_game(const game &entry)
        {
            uint32_t code = 0;
            return read_game_code(entry.first_block, code) && code == entry.code;
        }

        bool cart_backup::holds_vault(const game &entry, uint8_t save_class, int vault)
        {
            const vault_record wanted = new_vault(entry, save_class);
            uint8_t sample[sample_size];
            return read_sample(vault, sample) && std::memcmp(sample, &wanted, sizeof(wanted)) == 0;
        }
    }
}
