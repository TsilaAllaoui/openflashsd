#include "cart_layout.h"

namespace openflash
{
    namespace cart_layout
    {
        namespace
        {
            constexpr uint32_t save_map_magic = 0x3156534D;     // MSV1
            constexpr uint32_t owner_magic = 0x31524F53;        // SOR1
            constexpr uint32_t vault_magic = 0x31525653;        // SVR1
            constexpr uint32_t isolated_vault_tag = 0x314F5349; // ISO1
            constexpr uint8_t no_vault = 0xFF;

            // Operations that did not finish: delete, add and vault maintenance.
            constexpr uint32_t pending_magics[] = {0x314C4544, 0x31444441, 0x31504D56};

            constexpr uint8_t flags_ready_isolated = 0x11;
            constexpr uint8_t layout_mode_control_block = 0xC1;

            uint32_t read_u32(const uint8_t *data)
            {
                return data[0] | (static_cast<uint32_t>(data[1]) << 8) | (static_cast<uint32_t>(data[2]) << 16)
                       | (static_cast<uint32_t>(data[3]) << 24);
            }

            // Every record ends with the XOR of its words and a start value of its kind.
            template <typename Record> uint32_t guard(const Record &record, uint32_t start)
            {
                const auto *data = reinterpret_cast<const uint8_t *>(&record);

                for (size_t i = 0; i < offsetof(Record, guard); i += 4)
                    start ^= read_u32(data + i);

                return start;
            }

            // The last free block outside the new game, 0 when there is none.
            int find_vault(const config &layout, int first_block, int blocks)
            {
                // The last block cannot be one, because its number means "no vault".
                for (int vault = no_vault - 1; vault > 0; --vault)
                    if (!block_used(layout, vault) && (vault < first_block || vault >= first_block + blocks))
                        return vault;

                return 0;
            }

            bool inside(int block, const game &entry)
            {
                return block >= entry.first_block && block < entry.first_block + entry.blocks;
            }

            bool valid_window(const game &entry)
            {
                const int blocks = entry.blocks;

                // The mapper needs a power of two, aligned to its size. That also keeps it in one bank.
                return blocks != 0 && blocks <= blocks_per_bank && (blocks & (blocks - 1)) == 0
                       && (entry.first_block & (blocks - 1)) == 0 && entry.first_block != 0 && entry.size != 0
                       && entry.size <= blocks * block_size;
            }
        }

        uint32_t map_guard(const save_map &map)
        {
            return guard(map, 0xC35A91E7);
        }

        bool is_owner_record(const owner_record &record)
        {
            return record.magic == owner_magic && (record.type == owner_active || record.type == owner_none)
                   && record.guard == guard(record, 0x37A51C92);
        }

        uint32_t save_size(uint8_t save_class)
        {
            switch (save_class)
            {
                case class_sram:
                    return 32 * 1024;

                case class_eeprom_512b:
                    return 512;

                case class_eeprom_8k:
                    return 8 * 1024;

                case class_flash_64k:
                    return 64 * 1024;

                case class_flash_128k:
                case class_raw:
                    return 128 * 1024;

                default:
                    return 0;
            }
        }

        uint32_t save_key(const game &entry)
        {
            uint32_t hash = 2166136261u;
            const auto add = [&hash](uint8_t value) { hash = (hash ^ value) * 16777619u; };

            for (int i = 0; i < 4; ++i)
                add(static_cast<uint8_t>(entry.code >> (i * 8)));

            add(entry.first_block);

            for (char character : entry.title)
                add(static_cast<uint8_t>(character));

            return hash ? hash : 1;
        }

        check check_config(const config &layout)
        {
            if (layout.magic != config_magic)
                return check::NOT_FOUND;

            // The mapper and FRAM values are the only ones OpenFlash works with.
            if (layout.version != 4 || layout.bytes != sizeof(config) || layout.count > max_games
                || layout.layout_mode != layout_mode_control_block || layout.blocks_per_bank != blocks_per_bank
                || layout.banks != 4 || layout.mapper_address != 0x0E000000 || layout.bank_shift != 4)
                return check::DAMAGED;

            for (int i = 0; i < 4; ++i)
                if (layout.mapper_offsets[i] != i + 2)
                    return check::DAMAGED;

            const uint32_t pending = read_u32(layout.pending);

            for (uint32_t magic : pending_magics)
                if (pending == magic)
                    return check::PENDING;

            const save_map &saves = layout.saves;

            if (saves.magic != save_map_magic || saves.version != 1 || saves.bytes != sizeof(save_map)
                || saves.guard != map_guard(saves) || saves.flags != flags_ready_isolated
                || saves.total_size != fram_size || saves.window_address != 0x0E000000
                || saves.window_size != fram_size / 2 || saves.bank_count != 2 || saves.restore_bank != 0
                || saves.selector_address != 0x09000000)
                return check::DAMAGED;

            for (int i = 0; i < max_games; ++i)
            {
                const uint8_t vault = saves.vault[i];

                if (i >= layout.count || saves.save_class[i] == class_none)
                {
                    if (saves.save_class[i] != class_none || vault != no_vault)
                        return check::DAMAGED;
                }
                else if (save_size(saves.save_class[i]) == 0 || vault == 0)
                    return check::DAMAGED;

                if (i >= layout.count)
                    continue;

                const game &entry = layout.games[i];

                if (!valid_window(entry))
                    return check::DAMAGED;

                for (int j = 0; j < layout.count; ++j)
                {
                    const game &other = layout.games[j];

                    // Aligned powers of two overlap only when one contains the start of the other.
                    if (j != i && inside(entry.first_block, other))
                        return check::DAMAGED;

                    if (saves.save_class[i] != class_none
                        && (inside(vault, other)
                            || (j != i && saves.save_class[j] != class_none && saves.vault[j] == vault)))
                        return check::DAMAGED;
                }
            }

            return check::OK;
        }

        bool menu_complete(const uint8_t *names_start, const uint8_t *names_end)
        {
            // Every name ends with a 0, the unused ones only have zeros.
            return read_u32(names_start) == names_magic
                   && read_u32(names_start + 4) == (names_version | static_cast<uint32_t>(sizeof(name_table)) << 16)
                   && names_end[names_edge_size - 1] == 0;
        }

        bool block_used(const config &layout, int block)
        {
            if (block <= 0 || block >= block_count)
                return true;

            for (int i = 0; i < layout.count; ++i)
                if (inside(block, layout.games[i])
                    || (layout.saves.save_class[i] != class_none && layout.saves.vault[i] == block))
                    return true;

            return false;
        }

        int blocks_for(uint32_t game_size)
        {
            int blocks = 1;

            while (blocks < block_count && blocks * block_size < game_size)
                blocks *= 2;

            return blocks;
        }

        // The same choice as GBABR: the smallest gap that fits, and saves at the end of the chip.
        place find_place(const config &layout, int blocks, bool with_vault)
        {
            place best = {0, no_vault};
            int best_gap = block_count + 1;

            for (int bank = 0; bank < block_count && blocks <= blocks_per_bank; bank += blocks_per_bank)
            {
                for (int block = bank; block < bank + blocks_per_bank; ++block)
                {
                    if (block_used(layout, block))
                        continue;

                    int end = block;

                    while (end < bank + blocks_per_bank && !block_used(layout, end))
                        ++end;

                    // The mapper needs a start that is a multiple of the size.
                    for (int start = (block + blocks - 1) / blocks * blocks; start + blocks <= end; start += blocks)
                    {
                        const int vault = with_vault ? find_vault(layout, start, blocks) : no_vault;

                        if (vault == 0 || end - block >= best_gap)
                            continue;

                        best_gap = end - block;
                        best = {start, vault};
                    }

                    block = end;
                }
            }

            return best;
        }

        int largest_free_place(const config &layout)
        {
            int blocks = blocks_per_bank;

            while (blocks > 0 && find_place(layout, blocks, false).first_block == 0)
                blocks /= 2;

            return blocks;
        }

        int free_blocks(const config &layout)
        {
            int count = 0;

            for (int block = 0; block < block_count; ++block)
                count += !block_used(layout, block);

            return count;
        }

        vault_record new_vault(const game &entry, uint8_t save_class)
        {
            vault_record record = {};
            record.magic = vault_magic;
            record.generation = 1;
            record.key = save_key(entry);
            record.tag = isolated_vault_tag;
            record.bytes = fram_size;
            record.type = 1;
            record.save_class = save_class;
            record.guard = guard(record, 0x5A19C37D);
            return record;
        }

        uint32_t backup_size(const backup_header &header)
        {
            uint32_t size = blocks_offset + trailer_size;

            for (int i = 0; i < block_count; ++i)
                if (has_block(header, i))
                    size += block_size;

            return size;
        }

        uint32_t backup_block_offset(const backup_header &header, int block)
        {
            if (!has_block(header, block))
                return 0;

            uint32_t offset = blocks_offset;

            for (int i = 0; i < block; ++i)
                if (has_block(header, i))
                    offset += block_size;

            return offset;
        }
    }
}
