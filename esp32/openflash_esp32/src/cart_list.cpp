#include "cart_list.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

namespace openflash
{
    namespace esp32
    {
        using namespace cart_layout;

        namespace
        {
            constexpr uint8_t short_names_magic = 0xD7;
            constexpr uint32_t reclaimed_magic = 0x31485246;
            constexpr uint32_t reclaimed_guard = 0xB16B00B5;

            constexpr size_t title_length = title_size - 1; // The last character is a 0
            constexpr size_t short_name_length = sizeof(config::short_names[0]);

            std::string title_from_file(const std::string &file_name)
            {
                // Up to the extension or notes in brackets.
                std::string title = file_name.substr(0, file_name.find_first_of(".[("));

                for (char &character : title)
                    if (character == '_' || character < 32 || character > 126)
                        character = ' ';

                return title;
            }

            void remove_end_spaces(std::string &text)
            {
                text.erase(text.find_last_not_of(' ') + 1);
            }

            // GBABR shows a name only when its tag belongs to the entry.
            uint8_t make_short_name_tag(const game &entry)
            {
                uint8_t tag = 0x0B ^ entry.first_block;

                for (int i = 0; i < 4; ++i)
                    tag ^= static_cast<uint8_t>(entry.code >> (i * 8));

                for (char character : entry.title)
                    tag = static_cast<uint8_t>((tag << 1) | (tag >> 7)) ^ static_cast<uint8_t>(character);

                tag = (tag ^ (tag >> 4)) & 15;
                return tag ? tag : 15;
            }

            uint32_t make_reclaimed_guard(const reclaimed_map &map)
            {
                uint32_t guard = reclaimed_guard ^ map.magic;

                for (int i = 0; i < block_count / 32; ++i)
                    guard ^= map.blocks[i];

                return guard;
            }

            // Closes the gap in a list and clears its last entry.
            template <typename Item> void remove_item(Item *items, int count, int index, const Item &empty)
            {
                for (int i = index; i + 1 < count; ++i)
                    items[i] = items[i + 1];

                items[count - 1] = empty;
            }

            struct short_name
            {
                uint8_t characters[short_name_length];
            };
        }

        std::string title_of(const game &entry)
        {
            return std::string(entry.title, strnlen(entry.title, title_size));
        }

        std::string code_text(uint32_t code)
        {
            char text[9] = {};
            std::memcpy(text, &code, sizeof(code));

            for (int i = 0; i < 4; ++i)
            {
                if (!isalnum(static_cast<unsigned char>(text[i])))
                {
                    snprintf(text, sizeof(text), "%08lX", static_cast<unsigned long>(code));
                    break;
                }
            }

            return text;
        }

        const char *save_class_text(uint8_t save_class)
        {
            switch (save_class)
            {
                case class_none:
                    return "no save";

                case class_sram:
                    return "SRAM 32K";

                case class_eeprom_512b:
                    return "EEPROM 512B";

                case class_eeprom_8k:
                    return "EEPROM 8K";

                case class_flash_64k:
                    return "FLASH 64K";

                case class_flash_128k:
                    return "FLASH 128K";

                default:
                    return "unknown save";
            }
        }

        int cart_list::find(const game &entry) const
        {
            for (int i = 0; i < layout.count; ++i)
            {
                const game &other = layout.games[i];

                // Homebrew games often have no code.
                if (other.code == entry.code
                    && (entry.code != 0
                        || (other.size == entry.size && std::memcmp(other.title, entry.title, title_size) == 0)))
                    return i;
            }

            return -1;
        }

        game cart_list::make_entry(const new_game &new_game) const
        {
            game entry = {};
            entry.code = new_game.code;
            entry.size = new_game.size;

            std::string title = title_from_file(new_game.file_name).substr(0, title_length);
            remove_end_spaces(title);

            if (title.empty())
                title = "HOMEBREW";

            std::memcpy(entry.title, title.data(), title.size());
            return entry;
        }

        void cart_list::add(const new_game &new_game, const place &place)
        {
            const int index = layout.count++;
            game &entry = layout.games[index];
            entry = make_entry(new_game);
            entry.first_block = static_cast<uint8_t>(place.first_block);
            entry.blocks = static_cast<uint8_t>(blocks_for(new_game.size));

            layout.saves.save_class[index] = new_game.save_class;
            layout.saves.vault[index] = static_cast<uint8_t>(place.vault);
            layout.saves.guard = map_guard(layout.saves);

            set_title(index, new_game.file_name);
            set_long_name(index, new_game.file_name);
            set_reclaimed(entry.first_block, entry.blocks, false);

            if (new_game.save_class != class_none)
                set_reclaimed(place.vault, 1, false);
        }

        void cart_list::remove(int index)
        {
            const game entry = layout.games[index];
            save_map &saves = layout.saves;
            repair_names();

            // GBABR uses the space again and shows it as free.
            set_reclaimed(entry.first_block, entry.blocks, true);

            if (saves.save_class[index] != class_none)
                set_reclaimed(saves.vault[index], 1, true);

            for (int i = index; i + 1 < layout.count; ++i)
                set_short_name_tag(i, get_short_name_tag(i + 1));

            set_short_name_tag(layout.count - 1, 0);

            remove_item(layout.games, layout.count, index, game{});
            remove_item(saves.save_class, layout.count, index, class_none);
            remove_item(saves.vault, layout.count, index, uint8_t{0xFF});
            remove_item(reinterpret_cast<short_name *>(layout.short_names), layout.count, index, short_name{});
            remove_item(names.names, layout.count, index, long_name{});
            --layout.count;
            saves.guard = map_guard(saves);
        }

        // Characters 12 to 14 of the title have their own place.
        void cart_list::set_title(int index, const std::string &file_name)
        {
            const std::string title = title_from_file(file_name);
            std::string rest = title.size() > title_length ? title.substr(title_length, short_name_length) : "";
            remove_end_spaces(rest);

            if (layout.short_names_magic != short_names_magic)
            {
                std::memset(layout.short_names, 0, sizeof(layout.short_names));
                std::memset(layout.short_name_tags, 0, sizeof(layout.short_name_tags));
                layout.short_names_magic = short_names_magic;
            }

            std::memset(layout.short_names[index], 0, short_name_length);
            std::memcpy(layout.short_names[index], rest.data(), rest.size());
            set_short_name_tag(index, make_short_name_tag(layout.games[index]));
        }

        uint8_t cart_list::get_short_name_tag(int index) const
        {
            return (layout.short_name_tags[index / 2] >> (index % 2 * 4)) & 15;
        }

        void cart_list::set_short_name_tag(int index, uint8_t tag)
        {
            uint8_t &tags = layout.short_name_tags[index / 2];
            const int shift = index % 2 * 4;
            tags = static_cast<uint8_t>((tags & (0xF0 >> shift)) | (tag << shift));
        }

        void cart_list::set_default_name(int index)
        {
            const game &entry = layout.games[index];
            std::string name = title_of(entry);

            if (name.empty())
                name = entry.code ? "UNTITLED" : "HOMEBREW";

            if (name.size() == title_length && layout.short_names_magic == short_names_magic
                && get_short_name_tag(index) == make_short_name_tag(entry))
            {
                const auto *rest = reinterpret_cast<const char *>(layout.short_names[index]);
                name.append(rest, strnlen(rest, short_name_length));
            }

            long_name &record = names.names[index];
            record = {};
            record.tag = save_key(entry);
            std::memcpy(record.text, name.data(), name.size());
        }

        // Names of other games stay, unless they are missing.
        void cart_list::repair_names()
        {
            for (int i = 0; i < max_games; ++i)
            {
                if (i >= layout.count)
                    names.names[i] = {};
                else if (names.names[i].tag != save_key(layout.games[i]))
                    set_default_name(i);
            }
        }

        void cart_list::set_long_name(int index, const std::string &file_name)
        {
            repair_names();

            std::string source = file_name;

            if (source.size() >= 4)
            {
                std::string extension = source.substr(source.size() - 4);

                for (char &character : extension)
                    character = static_cast<char>(tolower(static_cast<unsigned char>(character)));

                if (extension == ".gba")
                    source.resize(source.size() - 4);
            }

            // Characters of the font in the menu.
            std::string name;

            for (char character : source)
            {
                character = static_cast<char>(toupper(static_cast<unsigned char>(character)));

                if (!isalnum(static_cast<unsigned char>(character))
                    && (character == 0 || !std::strchr("->?().'&+!,:/#", character)))
                    character = ' ';

                if (character == ' ' && !name.empty() && name.back() == ' ')
                    continue;

                name += character;

                if (name.size() == sizeof(long_name::text) - 1)
                    break;
            }

            remove_end_spaces(name);

            if (name.empty())
                return;

            std::memset(names.names[index].text, 0, sizeof(long_name::text));
            std::memcpy(names.names[index].text, name.data(), name.size());
        }

        void cart_list::set_reclaimed(int first_block, int blocks, bool reclaimed)
        {
            reclaimed_map &map = layout.reclaimed;

            if (map.magic != reclaimed_magic || map.guard != make_reclaimed_guard(map))
            {
                if (!reclaimed)
                    return;

                map = {};
                map.magic = reclaimed_magic;
            }

            for (int block = first_block; block < first_block + blocks; ++block)
            {
                const uint32_t bit = 1u << (block % 32);

                if (reclaimed)
                    map.blocks[block / 32] |= bit;
                else
                    map.blocks[block / 32] &= ~bit;
            }

            map.guard = make_reclaimed_guard(map);
        }
    }
}
