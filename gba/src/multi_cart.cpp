#include "multi_cart.h"

#include <cstring>

#include "bn_common.h"

#include "cart_bus.h"
#include "cart_content.h"

namespace openflash
{
    namespace gba
    {
        namespace multi_cart
        {
            using namespace cart_layout;

            namespace
            {
                multi_game_chip *chip = nullptr;

                // Aligned, because the cartridge is read in words.
                alignas(4) BN_DATA_EWRAM_BSS config list;
                alignas(4) BN_DATA_EWRAM_BSS owner_record owner;
                alignas(4) BN_DATA_EWRAM_BSS backup_header header;
                state list_state = state::NOT_FOUND;
                int active_index = -1;

                uint8_t mapper_bytes[multi_game_chip::mapper_size];
                bool session = false;
                bool mapper_used = false;

                cart_content::checksum backup_sum;
                uint32_t backup_summed = 0; // Bytes that are part of backup_sum

                void read_rom(uint32_t offset, void *output, int size)
                {
                    auto *words = static_cast<uint32_t *>(output);

                    for (int i = 0; i < size / 4; ++i)
                        words[i] = cart_bus::read32(offset + i * 4);
                }

                void read_chip(uint32_t address, void *output, int size)
                {
                    read_rom(chip->map(address), output, size);
                }

                // The same entry, maybe at another position in the list.
                bool same_game(const config &new_list, int new_index, int index)
                {
                    return std::memcmp(&new_list.games[new_index], &list.games[index], sizeof(game)) == 0
                           && new_list.saves.save_class[new_index] == list.saves.save_class[index]
                           && new_list.saves.vault[new_index] == list.saves.vault[index];
                }

                void find_owner()
                {
                    for (int i = 0; i < owner_record_count; ++i)
                    {
                        alignas(4) owner_record record;
                        const uint32_t address = owner_log_offset + i * sizeof(record);

                        // Most records are blank.
                        if (cart_bus::read32(address) == 0xFFFFFFFF)
                            continue;

                        read_rom(address, &record, sizeof(record));

                        if (is_owner_record(record) && record.generation > owner.generation)
                            owner = record;
                    }
                }

                void find_active_game()
                {
                    if (owner.type != owner_active)
                        return;

                    for (int i = 0; i < list.count; ++i)
                        if (list.saves.save_class[i] != class_none && save_key(list.games[i]) == owner.key)
                            active_index = i;
                }

                // One kind of content at a time. Returns the size that was read.
                int read_backup_part(uint32_t offset, uint8_t *data, int size)
                {
                    const auto limit = [size](uint32_t available)
                    { return static_cast<uint32_t>(size) < available ? size : static_cast<int>(available); };

                    if (offset < samples_offset)
                    {
                        const int count = limit(samples_offset - offset);
                        std::memcpy(data, reinterpret_cast<const uint8_t *>(&header) + offset, count);
                        return count;
                    }

                    if (offset < fram_offset)
                    {
                        const uint32_t position = (offset - samples_offset) % sample_size;
                        const uint32_t block = (offset - samples_offset) / sample_size;
                        const int count = limit(sample_size - position);
                        read_chip(block * block_size + position, data, count);
                        return count;
                    }

                    if (offset < blocks_offset)
                    {
                        const int count = limit(blocks_offset - offset);
                        read_save(offset - fram_offset, data, count);
                        return count;
                    }

                    int number = static_cast<int>((offset - blocks_offset) / block_size);
                    int block = 0;

                    while (!has_block(header, block) || number-- > 0)
                        ++block;

                    const uint32_t position = (offset - blocks_offset) % block_size;
                    const int count = limit(block_size - position);
                    read_chip(block * block_size + position, data, count);
                    return count;
                }
            }

            bool use(flash_chip &new_chip)
            {
                chip = new_chip.multi_game();
                return chip && new_chip.info().size == chip_size;
            }

            state load()
            {
                active_index = -1;
                std::memset(&owner, 0, sizeof(owner));
                std::memset(&list, 0, sizeof(list));
                list_state = state::NOT_FOUND;

                // Also without a list: the ESP32 needs it to repair the FRAM, see OPEN_CART.
                find_owner();

                if (cart_bus::read32(config_offset) != config_magic)
                    return list_state;

                read_rom(config_offset, &list, sizeof(list));

                uint32_t names_start[names_edge_size / 4];
                uint32_t names_end[names_edge_size / 4];
                read_rom(names_offset, names_start, names_edge_size);
                read_rom(names_end_offset, names_end, names_edge_size);

                switch (check_config(list))
                {
                    case check::OK:
                        if (!menu_complete(reinterpret_cast<const uint8_t *>(names_start),
                                           reinterpret_cast<const uint8_t *>(names_end)))
                        {
                            list_state = state::DAMAGED;
                            break;
                        }

                        list_state = state::READY;
                        find_active_game();
                        break;

                    case check::PENDING:
                        list_state = state::UNFINISHED;
                        break;

                    default:
                        list_state = state::DAMAGED;
                        break;
                }

                return list_state;
            }

            const config &get_list()
            {
                return list;
            }

            const owner_record &get_owner()
            {
                return owner;
            }

            const game *get_active_game()
            {
                return active_index < 0 ? nullptr : &list.games[active_index];
            }

            uint8_t get_active_class()
            {
                return active_index < 0 ? class_none : list.saves.save_class[active_index];
            }

            void get_mapper_bytes(uint8_t *bytes)
            {
                chip->read_fram(multi_game_chip::mapper_offset, bytes, sizeof(mapper_bytes));
            }

            bool start(const uint8_t *bytes, bool whole_chip)
            {
                std::memcpy(mapper_bytes, bytes, sizeof(mapper_bytes));
                session = true;
                mapper_used = whole_chip;
                return !whole_chip || chip->open();
            }

            bool started()
            {
                return session;
            }

            bool finish()
            {
                session = false;

                uint8_t current[sizeof(mapper_bytes)];
                get_mapper_bytes(current);

                if (!mapper_used && std::memcmp(current, mapper_bytes, sizeof(current)) == 0)
                    return true;

                return chip->lock(mapper_bytes);
            }

            void read_save(uint32_t offset, uint8_t *data, int size)
            {
                chip->read_fram(offset, data, size);

                if (!session)
                    return;

                // The mapper may be using these.
                for (uint32_t i = 0; i < sizeof(mapper_bytes); ++i)
                {
                    const uint32_t position = multi_game_chip::mapper_offset + i;

                    if (position >= offset && position < offset + size)
                        data[position - offset] = mapper_bytes[i];
                }
            }

            bool write_save(uint32_t offset, const uint8_t *data, int size)
            {
                if (!chip->is_locked() && !chip->lock(mapper_bytes))
                    return false;

                chip->write_fram(offset, data, size);

                for (int i = 0; i < size; i += 64)
                {
                    uint8_t check[64];
                    const int count = size - i < 64 ? size - i : 64;
                    chip->read_fram(offset + i, check, count);

                    if (std::memcmp(check, data + i, count) != 0)
                        return false;
                }

                return true;
            }

            uint32_t prepare_backup(backup_content content, uint32_t game_key)
            {
                std::memset(&header, 0, sizeof(header));
                header.magic = backup_magic;
                header.version = backup_version;
                header.bytes = sizeof(header);

                if (active_index >= 0)
                {
                    header.owner_key = owner.key;
                    header.owner_generation = owner.generation;
                }

                const auto store = [](int block) { header.blocks[block / 8] |= 1 << (block % 8); };
                store(0);

                for (int i = 1; i < block_count && content == backup_content::CHIP; ++i)
                    store(i);

                for (int i = 0; i < list.count && list_state == state::READY; ++i)
                {
                    const bool chosen = i != active_index && save_key(list.games[i]) == game_key;

                    if (list.saves.save_class[i] != class_none && (content == backup_content::SAVES || chosen))
                        store(list.saves.vault[i]);
                }

                header.file_size = backup_size(header);
                backup_sum = cart_content::checksum();
                backup_summed = 0;
                return header.file_size;
            }

            void read_backup(uint32_t offset, uint8_t *data, int size)
            {
                const uint32_t content_end = header.file_size - trailer_size;
                const uint32_t start = offset;
                uint8_t *output = data;

                while (size > 0 && offset < content_end)
                {
                    const uint32_t left = content_end - offset;
                    const int count = read_backup_part(offset,
                                                       output,
                                                       static_cast<uint32_t>(size) < left ? size : left);
                    offset += count;
                    output += count;
                    size -= count;
                }

                // A repeated part must not count twice.
                if (offset > backup_summed)
                {
                    const uint32_t *words = reinterpret_cast<const uint32_t *>(data + (backup_summed - start));
                    cart_content::add_to_checksum(backup_sum, words, static_cast<int>(offset - backup_summed));
                    backup_summed = offset;
                }

                if (size > 0)
                    std::memcpy(output, reinterpret_cast<const uint8_t *>(&backup_sum) + (offset - content_end), size);
            }

            bool is_free(uint32_t address, uint32_t size)
            {
                if (list_state != state::READY || size == 0 || size > bank_size || address >= chip_size
                    || size > chip_size - address)
                    return false;

                for (uint32_t block = address / block_size; block <= (address + size - 1) / block_size; ++block)
                    if (block_used(list, static_cast<int>(block)))
                        return false;

                return true;
            }

            bool adds_one_game(const config &new_list)
            {
                if (check_config(new_list) != check::OK || new_list.count != list.count + 1
                    || new_list.resident_entry != list.resident_entry)
                    return false;

                for (int i = 0; i < list.count; ++i)
                    if (!same_game(new_list, i, i))
                        return false;

                return true;
            }

            int removed_game(const config &new_list)
            {
                if (check_config(new_list) != check::OK || new_list.count + 1 != list.count
                    || new_list.resident_entry != list.resident_entry)
                    return -1;

                int index = 0;

                while (index < new_list.count && same_game(new_list, index, index))
                    ++index;

                for (int i = index; i < new_list.count; ++i)
                    if (!same_game(new_list, i, i + 1))
                        return -1;

                return index;
            }
        }
    }
}
