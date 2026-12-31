#include "cart_manager.h"

#include <Arduino.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "cart_messages.h"

namespace openflash
{
    namespace esp32
    {
        using namespace cart_layout;

        namespace
        {

            // Bytes 2 to 5 of the FRAM while a process uses the cartridge.
            constexpr const char *open_cart_path = "/backup/cart/open.bin";

            constexpr uint32_t code_offset = 0xAC;

            struct open_cart_note
            {
                uint32_t key;
                uint32_t generation;
                uint8_t bytes[4];
            };

            void print(const char *format, ...)
            {
                char text[200];
                va_list arguments;
                va_start(arguments, format);
                vsnprintf(text, sizeof(text), format, arguments);
                va_end(arguments);
                Serial.println(text);
            }

            unsigned long block_address(int block)
            {
                return static_cast<unsigned long>(block * block_size);
            }

            // Copies the part of [start, start + size) that belongs into this piece of data.
            void overlay(uint32_t offset,
                         uint8_t *data,
                         uint32_t data_size,
                         uint32_t start,
                         const void *source,
                         uint32_t size)
            {
                const uint32_t first = std::max(offset, start);
                const uint32_t last = std::min(offset + data_size, start + size);

                if (first < last)
                    std::memcpy(data + (first - offset),
                                static_cast<const uint8_t *>(source) + (first - start),
                                last - first);
            }

            std::string file_name(const std::string &path)
            {
                return path.substr(path.rfind('/') + 1);
            }

            const char *check_text(check result)
            {
                switch (result)
                {
                    case check::OK:
                        return "usable list";

                    case check::PENDING:
                        return "GBABR has to finish an operation";

                    case check::DAMAGED:
                        return "damaged or unknown list";

                    default:
                        return "no list";
                }
            }

            constexpr char backup_damaged[] = "Backup is damaged\nTry again, or use\nanother SD card.";
            constexpr char backup_unreadable[] = "Can't read backup\nCheck the SD card.";
            constexpr char rom_unreadable[] = "Can't read ROM\nCheck the file and\nthe SD card.";
            constexpr char stopped[] = "Stopped\nYou typed no.";
            constexpr char wrong_new_list[] = "New list is wrong\nThis is a mistake in\nOpenFlash.";

            std::string size_text(int blocks)
            {
                return blocks == 1 ? "512 KB" : std::to_string(blocks / 2) + " MB";
            }

            uint8_t save_class_of(uint8_t type)
            {
                switch (type)
                {
                    case SFW_SAVE_SRAM:
                        return class_sram;

                    case SFW_SAVE_EEPROM4K:
                        return class_eeprom_512b;

                    case SFW_SAVE_EEPROM64K:
                        return class_eeprom_8k;

                    case SFW_SAVE_FLASH512K:
                        return class_flash_64k;

                    case SFW_SAVE_FLASH1024K:
                        return class_flash_128k;

                    default:
                        return class_raw;
                }
            }
        }

        cart_manager::cart_manager(i_filesystem &filesystem, file_reader &reader, save_patcher &patcher) :
            _filesystem(filesystem),
            _reader(reader),
            _save_patcher(patcher),
            _current(reader),
            _source(reader)
        {
        }

        // Backup files

        // Newest first.
        std::vector<std::string> cart_manager::backup_files()
        {
            std::vector<file_entry> entries;
            std::vector<std::string> files;

            if (!_filesystem.exists(backup_folder))
                return files;

            _filesystem.list_directory(backup_folder, entries);

            for (const auto &entry : entries)
                if (entry.path.size() > 4 && entry.path.compare(entry.path.size() - 4, 4, ".ofc") == 0)
                    files.push_back(entry.path);

            std::sort(files.rbegin(), files.rend());
            return files;
        }

        std::string cart_manager::find_backup(const std::string &name, bool with_saves)
        {
            cart_backup backup(_reader);

            if (!name.empty())
            {
                const std::string path = std::string(backup_folder) + "/" + file_name(name);
                return _filesystem.exists(path) && backup.open(path) ? path : "";
            }

            config list;

            for (const auto &path : backup_files())
                if (backup.open(path) && backup.read_list(list) == check::OK
                    && (!with_saves || backup.holds_saves(list)))
                    return path;

            return "";
        }

        std::string cart_manager::new_backup_path()
        {
            int number = 1;

            // The highest number is the newest one, also after older files were deleted.
            for (const auto &path : backup_files())
            {
                int used = 0;

                if (sscanf(file_name(path).c_str(), "cart_%d.ofc", &used) == 1)
                    number = std::max(number, used + 1);
            }

            if (number > 9999)
                return "";

            char path[48];
            snprintf(path, sizeof(path), "%s/cart_%04d.ofc", backup_folder, number);
            return _filesystem.exists(path) ? "" : path;
        }

        void cart_manager::backup_finished(const std::string &path)
        {
            _current_path = path;
        }

        // Start and end of a process

        cart_job cart_manager::take_job()
        {
            const cart_job job = _job;
            _job = cart_job::NONE;

            if (job != cart_job::NONE)
                print("The GBA starts now. Keep both devices on.");

            if (job == cart_job::RESTORE || job == cart_job::FULL_RESTORE)
            {
                _source_path = _requested_path;
                _restore_all = _requested_all;
            }

            return job;
        }

        bool cart_manager::open_cart(uint32_t key, uint32_t generation, uint8_t *bytes)
        {
            forget_plan();
            _current_path.clear();

            open_cart_note note = {};

            const bool interrupted = _filesystem.exists(open_cart_path)
                                     && _reader.read(open_cart_path, 0, &note, sizeof(note)) && note.key == key
                                     && note.generation == generation;
            _reader.forget();

            if (interrupted)
            {
                if (std::memcmp(bytes, note.bytes, sizeof(note.bytes)) != 0)
                    print("Repairing the save after an interrupted process");

                std::memcpy(bytes, note.bytes, sizeof(note.bytes));
                return true;
            }

            note.key = key;
            note.generation = generation;
            std::memcpy(note.bytes, bytes, sizeof(note.bytes));

            return _filesystem.create_file(open_cart_path)
                   && _filesystem.append_file(reinterpret_cast<const uint8_t *>(&note), sizeof(note))
                   && _filesystem.close_file();
        }

        void cart_manager::close_cart()
        {
            if (_filesystem.exists(open_cart_path))
                _filesystem.remove_file(open_cart_path);
        }

        void cart_manager::forget_plan()
        {
            _step = step::IDLE;
            _on_screen = false;
            _question.clear();
            _reader.forget();
            _plan = cart_plan();
        }

        plan_state cart_manager::get_plan_state() const
        {
            switch (_step)
            {
                case step::CHECK_GAME:
                case step::PLACE_GAME:
                    return plan_state::CHECKING_GAME;

                case step::CHOOSE_GAME:
                case step::CONFIRM:
                    return plan_state::WAITING_FOR_ANSWER;

                default:
                    return plan_state::CHECKING_BACKUP;
            }
        }

        const std::string &cart_manager::get_question() const
        {
            return _question;
        }

        const cart_manager::cart_plan &cart_manager::get_plan() const
        {
            return _plan;
        }

        const std::string &cart_manager::get_error() const
        {
            return _error;
        }

        bool cart_manager::ready() const
        {
            return _step == step::READY;
        }

        void cart_manager::fail(const char *message)
        {
            _step = step::FAILED;
            _error = message;

            // The same text in one line.
            std::string line = _error;
            const size_t title_end = line.find('\n');

            if (title_end != std::string::npos)
                line.insert(title_end, 1, ':');

            std::replace(line.begin(), line.end(), '\n', ' ');
            print("Cartridge: stopped, nothing was changed. %s", line.c_str());
        }

        void cart_manager::ask(step question, const char *text)
        {
            _step = question;
            _reply = reply::NONE;
            print("%s", _on_screen ? "The answer is given on the GBA." : text);
        }

        void cart_manager::add_part(cart_part_kind kind, uint32_t address, uint32_t size)
        {
            _plan.parts.push_back({kind, address, size});
        }

        // Planning, one short step for each request of the GBA

        void cart_manager::start_plan(const screen_choice *choice)
        {
            _on_screen = choice != nullptr;

            if (choice && _action == cart_action::RESTORE)
            {
                _source_path = choice->backup_path;
                _restore_all = choice->everything;
            }

            if (_action == cart_action::RESTORE && _source_path.empty())
                fail("Nothing selected\nStart it again in\nthe terminal.");
            else
                start_check(_current, _current_path, step::CHECK_CURRENT);
        }

        // The terminal shows the list first. On the screen, the game was chosen before the backup.
        void cart_manager::choose_erase(const screen_choice *choice)
        {
            _chosen_game = -1;

            if (!_on_screen)
            {
                show_list(_current, _list.layout);
                ask(step::CHOOSE_GAME, "Type the number of the game to erase, or no to stop.");
                return;
            }

            for (int i = 0; choice && i < _list.layout.count; ++i)
                if (save_key(_list.layout.games[i]) == choice->game_key)
                    _chosen_game = i;

            if (_chosen_game < 0)
                fail("Game not found\nIt is not in the list\nof this cartridge.");
            else
                show_erase();
        }

        status cart_manager::plan(cart_action action,
                                  const std::string &game_path,
                                  uint32_t game_size,
                                  const screen_choice *choice)
        {
            switch (_step)
            {
                case step::IDLE:
                    _action = action;
                    _game_path = game_path;
                    _game_size = game_size;
                    start_plan(choice);
                    break;

                case step::CHECK_CURRENT:
                    if (!check_part(_current))
                        break;

                    if (_action == cart_action::RESTORE)
                        start_check(_source, _source_path, step::CHECK_SOURCE);
                    else if (!read_current_list())
                        break;
                    else if (_action == cart_action::INSTALL)
                    {
                        _save_patcher.reset();
                        _step = step::CHECK_GAME;
                    }
                    else
                        choose_erase(choice);

                    break;

                case step::CHECK_SOURCE:
                    if (check_part(_source))
                        show_restore();

                    break;

                case step::CHECK_GAME:
                    check_game();
                    break;

                case step::PLACE_GAME:
                    place_game();
                    break;

                case step::CHOOSE_GAME:
                    if (_reply == reply::NO)
                        fail(stopped);
                    else if (_chosen_game >= 0)
                        show_erase();

                    break;

                case step::CONFIRM:
                    if (_on_screen && choice && choice->confirmed)
                        _reply = reply::YES;

                    if (_reply == reply::NO)
                        fail(stopped);
                    else if (_reply == reply::YES && _action == cart_action::RESTORE)
                        plan_restore();
                    else if (_reply == reply::YES)
                        plan_erase();

                    break;

                default:
                    break;
            }

            if (_step == step::FAILED)
                return status::ERROR;

            return _step == step::READY ? status::OK : status::NOT_FINISHED_YET;
        }

        void cart_manager::start_check(cart_backup &backup, const std::string &path, step next_step)
        {
            _step = next_step;

            if (!backup.open(path))
                fail(backup_damaged);
        }

        bool cart_manager::check_part(cart_backup &backup)
        {
            switch (backup.check_part())
            {
                case cart_backup::state::GOOD:
                    return true;

                case cart_backup::state::DAMAGED:
                    fail(backup_damaged);
                    return false;

                case cart_backup::state::READ_ERROR:
                    fail(backup_unreadable);
                    return false;

                default:
                    return false;
            }
        }

        // The list may only be changed when it is complete and describes what is on the chip.
        bool cart_manager::read_current_list()
        {
            const check result = _current.read_list(_list.layout);

            if (!_current.read_names(_list.names))
            {
                fail(backup_unreadable);
                return false;
            }

            if (result == check::PENDING)
            {
                fail(cart_messages::list_unfinished);
                return false;
            }

            if (result != check::OK)
            {
                fail(cart_messages::list_damaged);
                return false;
            }

            for (int i = 0; i < _list.layout.count; ++i)
            {
                if (!_current.holds_game(_list.layout.games[i]))
                {
                    show_difference(_current, _list.layout.games[i]);
                    print("Type cart list to check all games. An older backup may have the right list: "
                          "cart restore menu [file]");
                    fail("List doesn't match\nThe games are not\nwhere the list says.\nSee the terminal.");
                    return false;
                }
            }

            if (_action == cart_action::INSTALL && _list.layout.count >= max_games)
            {
                fail(cart_messages::list_full);
                return false;
            }

            if (_action == cart_action::ERASE && _list.layout.count == 0)
            {
                fail("No games\nThe game list of this\ncartridge is empty.");
                return false;
            }

            return true;
        }

        // Adding a game

        void cart_manager::check_game()
        {
            if (_game_size > bank_size)
            {
                fail(cart_messages::rom_too_big);
                return;
            }

            const auto state = _reader.use(_game_path) ? _save_patcher.check_fram(_game_size)
                                                       : save_patcher::state::READ_ERROR;

            if (state == save_patcher::state::READ_ERROR)
                fail(rom_unreadable);
            else if (state != save_patcher::state::CHECKING)
                _step = step::PLACE_GAME;
        }

        void cart_manager::place_game()
        {
            uint8_t header[rom_header_size];

            if (!_reader.read(_game_path, 0, header, sizeof(header))
                || !_game_fixes.find(_filesystem, _game_size, header))
            {
                fail(rom_unreadable);
                return;
            }

            const auto *patch = _save_patcher.fram_plan();
            cart_list::new_game game = {file_name(_game_path), 0, 0, class_none};
            std::memcpy(&game.code, header + code_offset, sizeof(game.code));
            game.size = ((patch ? patch->virtual_size : _game_size) + 3) & ~3u;

            if (patch)
            {
                game.save_class = save_class_of(patch->save_type);
                _plan.patch = save_patch::SAVE_AUTOMATICALLY;
            }
            else if (_save_patcher.check_fram(_game_size) == save_patcher::state::UNSUPPORTED)
            {
                // The game may still save something, so it gets its own vault for the whole FRAM.
                game.save_class = class_raw;
                _plan.patch = save_patch::UNSUPPORTED;
            }

            if (_list.find(_list.make_entry(game)) >= 0)
            {
                fail(cart_messages::already_on_cart);
                return;
            }

            const bool with_vault = game.save_class != class_none;
            const int blocks = blocks_for(game.size);
            const place target = find_place(_list.layout, blocks, with_vault);

            if (target.first_block == 0)
            {
                const int largest = largest_free_place(_list.layout);
                char message[max_message_size + 1];
                cart_messages::write_cart_full(message, blocks, largest);
                fail(largest < blocks ? message : cart_messages::no_space_for_save);
                return;
            }

            _list.add(game, target);

            if (check_config(_list.layout) != check::OK)
            {
                fail(wrong_new_list);
                return;
            }

            const auto &entry = _list.layout.games[_list.layout.count - 1];

            if (with_vault)
            {
                _new_vault = new_vault(entry, game.save_class);
                add_part(cart_part_kind::ERASE, target.vault * block_size, block_size);
                add_part(cart_part_kind::WRITE, target.vault * block_size, sizeof(_new_vault));
            }

            // The game list comes last, so an interrupted process leaves the old one in place.
            add_part(cart_part_kind::WRITE, target.first_block * block_size, entry.size);
            add_part(cart_part_kind::WRITE, 0, sector_size);

            print("Cartridge: %s goes to %07lX, %lu KiB of %d KiB, %s",
                  title_of(entry).c_str(),
                  block_address(target.first_block),
                  static_cast<unsigned long>(entry.size / 1024),
                  static_cast<int>(blocks * block_size / 1024),
                  save_class_text(game.save_class));

            if (with_vault)
                print("Cartridge: its saves go to %07lX", block_address(target.vault));

            _step = step::READY;
        }

        // Restoring

        // Tells what would change.
        void cart_manager::show_restore()
        {
            config &wanted = _list.layout;

            if (_source.read_list(wanted) != check::OK)
            {
                fail("Backup has no list\nChoose another one.");
                return;
            }

            const auto &stored = _source.header();
            config current;
            const bool current_usable = _current.read_list(current) == check::OK;
            const bool all_saves = _source.holds_saves(wanted);
            const uint32_t owner = _current.header().owner_key;

            // A quick backup only has the save of the last game. It can undo the last change, but must
            // not replace the save of a game that was played since.
            if (_restore_all && !all_saves && (!current_usable || (owner != 0 && owner != stored.owner_key)))
            {
                fail("Backup too small\nA newer save would be\nlost. Use one with\nall saves.");
                return;
            }

            print("Restoring %s from %s",
                  _restore_all ? "everything in the file" : "the game list",
                  _source.path().c_str());
            print("The state of the cartridge is now in %s", _current.path().c_str());

            int incomplete = 0;
            int removed = 0;

            for (int i = 0; i < wanted.count; ++i)
            {
                const game &entry = wanted.games[i];
                const uint8_t save_class = wanted.saves.save_class[i];
                const uint8_t vault = wanted.saves.vault[i];
                const bool game_missing = !(_restore_all && has_block(stored, entry.first_block))
                                          && !_current.holds_game(entry);
                const bool save_missing = save_class != class_none && !(_restore_all && has_block(stored, vault))
                                          && !_current.holds_vault(entry, save_class, vault);

                if (game_missing)
                    print("WARNING: %s is no longer on the cartridge and will not start", title_of(entry).c_str());

                if (save_missing)
                    print("WARNING: the saves of %s are not at their place", title_of(entry).c_str());

                incomplete += game_missing || save_missing;
            }

            for (int i = 0; current_usable && i < current.count; ++i)
            {
                const uint32_t key = save_key(current.games[i]);
                bool stays = false;

                for (int j = 0; j < wanted.count; ++j)
                    stays = stays || save_key(wanted.games[j]) == key;

                if (stays)
                    continue;

                ++removed;
                print("WARNING: %s disappears from the menu%s",
                      title_of(current.games[i]).c_str(),
                      key == _current.header().owner_key ? ", and its newest save only stays in the new backup" : "");
            }

            if (_restore_all)
                print("WARNING: %s back to the state of that backup",
                      all_saves ? "all saves go" : "the save of the last game goes");

            if (_on_screen)
            {
                // The same warnings, short enough for the screen.
                _question = _restore_all ? "Restore all?" : "Restore layout?";

                if (removed > 0)
                    _question += "\nGames removed: " + std::to_string(removed);

                if (incomplete > 0)
                    _question += "\nIncomplete games: " + std::to_string(incomplete);

                if (_restore_all)
                    _question += all_saves ? "\nAll saves go back." : "\nLast save goes back.";
                else if (removed == 0 && incomplete == 0)
                    _question += "\nAll games stay.";
            }

            ask(step::CONFIRM, "Type yes to restore or no to stop.");
        }

        void cart_manager::plan_restore()
        {
            if (!_restore_all)
            {
                add_part(cart_part_kind::WRITE, 0, sector_size);
                _step = step::READY;
                return;
            }

            // Without an owner the menu ignores the FRAM. So it cannot store it for the wrong game
            // when this process is interrupted. The owner log comes back last.
            add_part(cart_part_kind::ERASE, owner_log_offset, sector_size);

            for (int block = 1; block < block_count; ++block)
            {
                if (!has_block(_source.header(), block))
                    continue;

                const uint32_t address = block * block_size;
                part &last = _plan.parts.back();

                if (last.kind == cart_part_kind::WRITE && last.address + last.size == address)
                    last.size += block_size;
                else
                    add_part(cart_part_kind::WRITE, address, block_size);
            }

            constexpr uint32_t owner_log_end = owner_log_offset + sector_size;
            add_part(cart_part_kind::WRITE, owner_log_end, block_size - owner_log_end);
            add_part(cart_part_kind::WRITE, 0, sector_size);
            add_part(cart_part_kind::WRITE, fram_address, fram_size);
            add_part(cart_part_kind::WRITE, owner_log_offset, sector_size);

            if (_plan.parts.size() > max_cart_parts)
                fail("Backup not usable\nIt has too many parts.");
            else
                _step = step::READY;
        }

        // Erasing a game

        // Tells what would be lost.
        void cart_manager::show_erase()
        {
            const config &list = _list.layout;
            const int index = _chosen_game;
            const game &entry = list.games[index];
            const std::string title = title_of(entry);

            print("%s will be erased: %d KiB at %07lX",
                  title.c_str(),
                  static_cast<int>(entry.blocks * block_size / 1024),
                  block_address(entry.first_block));

            if (list.saves.save_class[index] != class_none)
            {
                print("Its save at %07lX goes, too: %s",
                      block_address(list.saves.vault[index]),
                      save_class_text(list.saves.save_class[index]));
                print("A copy of the save stays in %s", _current.path().c_str());
            }

            print("The old data stays on the chip until its space is used again. All other games and saves stay.");

            if (_on_screen)
                _question = "Erase game?\n" + title;

            ask(step::CONFIRM, "Type yes to erase or no to stop.");
        }

        void cart_manager::plan_erase()
        {
            const game entry = _list.layout.games[_chosen_game];
            const bool in_fram = _list.layout.saves.save_class[_chosen_game] != class_none
                                 && _current.header().owner_key == save_key(entry);

            _list.remove(_chosen_game);

            if (check_config(_list.layout) != check::OK)
            {
                fail(wrong_new_list);
                return;
            }

            // Without its entry the space of the game is free. OpenFlash and GBABR both erase free space
            // before they use it, so doing it now would only take time.
            add_part(cart_part_kind::WRITE, 0, sector_size);

            // The menu must not store the FRAM for a game that is gone.
            if (in_fram)
            {
                add_part(cart_part_kind::ERASE, owner_log_offset, sector_size);
                add_part(cart_part_kind::WRITE, fram_address, fram_size);
            }

            _step = step::READY;
        }

        // New content of the cartridge

        bool cart_manager::read(uint32_t address, uint8_t *data, uint32_t size)
        {
            if (_step != step::READY)
                return false;

            return _action == cart_action::RESTORE ? _source.read(address, data, size)
                                                   : read_new_content(address, data, size);
        }

        // With the changed list.
        bool cart_manager::read_new_content(uint32_t address, uint8_t *data, uint32_t size)
        {
            if (address <= sector_size - size)
            {
                if (!_current.read(address, data, size))
                    return false;

                overlay(address, data, size, config_offset, &_list.layout, sizeof(_list.layout));
                overlay(address, data, size, names_offset, &_list.names, sizeof(_list.names));
                return true;
            }

            std::memset(data, 0xFF, size);

            // The save of an erased game.
            if (_action == cart_action::ERASE)
                return address >= fram_address && address - fram_address <= fram_size - size;

            const int index = _list.layout.count - 1;
            const game &entry = _list.layout.games[index];
            const uint32_t game_start = entry.first_block * block_size;

            if (address >= game_start && address - game_start < entry.size)
            {
                const uint32_t offset = address - game_start;
                const uint32_t available = offset < _game_size ? std::min(size, _game_size - offset) : 0;

                if (!_reader.use(_game_path) || (available != 0 && !_filesystem.read_file(offset, data, available))
                    || !_save_patcher.apply(offset, data, size))
                    return false;

                _game_fixes.apply(offset, data, size);
                return true;
            }

            const uint32_t vault_start = _list.layout.saves.vault[index] * block_size;

            if (_list.layout.saves.save_class[index] == class_none || address < vault_start
                || address - vault_start >= block_size)
                return false;

            overlay(address, data, size, vault_start, &_new_vault, sizeof(_new_vault));
            return true;
        }

        // Commands of the terminal

        void cart_manager::warn_if_open()
        {
            if (!_filesystem.exists(open_cart_path))
                return;

            print("WARNING: the last use of the multi-game cartridge was interrupted.");
            print("Before you start a game on it, back up its save once in OpenFlash. This repairs 4 bytes of it.");
        }

        void cart_manager::request_backup(bool full)
        {
            _job = full ? cart_job::FULL_BACKUP : cart_job::BACKUP;
            print("Waiting for the main menu of the GBA. %s", full ? "This takes about 20 minutes." : "");
        }

        void cart_manager::request_restore(bool all, const std::string &name)
        {
            const std::string path = find_backup(name, all);

            if (path.empty())
            {
                print("No usable backup found. Try: cart files");
                return;
            }

            _requested_path = path;
            _requested_all = all;
            _job = all ? cart_job::FULL_RESTORE : cart_job::RESTORE;
            print("Waiting for the main menu of the GBA to restore %s", path.c_str());
        }

        void cart_manager::request_erase()
        {
            _job = cart_job::ERASE;
            print("Waiting for the main menu of the GBA. After a backup, the list of games appears here.");
        }

        void cart_manager::answer(bool yes)
        {
            if (_on_screen && _step == step::CONFIRM)
                print("The answer is given on the GBA.");
            else if (_step == step::CONFIRM || (_step == step::CHOOSE_GAME && !yes))
                _reply = yes ? reply::YES : reply::NO;
            else
                print(_step == step::CHOOSE_GAME ? "Type the number of a game." : "There is no question");
        }

        void cart_manager::choose_game(int number)
        {
            if (_step != step::CHOOSE_GAME)
                print("There is no list to choose from. Try: cart erase");
            else if (number < 1 || number > _list.layout.count)
                print("There is no game with this number. Type another one, or no to stop.");
            else
                _chosen_game = number - 1;
        }

        void cart_manager::show_files()
        {
            const auto files = backup_files();

            if (files.empty())
                print("No backups in %s", backup_folder);

            for (const auto &path : files)
            {
                cart_backup backup(_reader);

                if (!backup.open(path))
                {
                    print("%s: damaged", file_name(path).c_str());
                    continue;
                }

                int blocks = 0;

                for (int block = 0; block < block_count; ++block)
                    blocks += has_block(backup.header(), block);

                config list;
                const check result = backup.read_list(list);
                const char *content = "list and saves";

                if (blocks == block_count)
                    content = "whole chip";
                else if (result == check::OK && !backup.holds_saves(list))
                    content = "list and last save";

                print("%s: %s, %s, %d games",
                      file_name(path).c_str(),
                      content,
                      check_text(result),
                      result == check::OK ? list.count : 0);
            }
        }

        void cart_manager::show_games(const std::string &name)
        {
            const std::string path = find_backup(name);
            cart_backup backup(_reader);

            if (path.empty() || !backup.open(path))
            {
                print("No usable backup found. Try: cart files");
                return;
            }

            config list;
            const check result = backup.read_list(list);
            print("%s: %s", path.c_str(), check_text(result));

            if (result == check::OK)
                show_list(backup, list);
        }

        void cart_manager::show_list(cart_backup &backup, const config &list)
        {
            for (int i = 0; i < list.count; ++i)
            {
                const game &entry = list.games[i];
                const uint8_t save_class = list.saves.save_class[i];

                print("%2d %-11s at %07lX, %lu KiB, %s, saves at %07lX%s",
                      i + 1,
                      title_of(entry).c_str(),
                      block_address(entry.first_block),
                      static_cast<unsigned long>(entry.size / 1024),
                      save_class_text(save_class),
                      save_class == class_none ? 0 : block_address(list.saves.vault[i]),
                      save_key(entry) == backup.header().owner_key ? ", played last" : "");

                if (!backup.holds_game(entry))
                    show_difference(backup, entry);
            }

            const int largest = largest_free_place(list);
            print("Largest free place for a game: %s", largest ? size_text(largest).c_str() : "none");
        }

        void cart_manager::show_difference(cart_backup &backup, const game &entry)
        {
            const std::string title = title_of(entry);
            uint32_t code = 0;

            if (!backup.read_game_code(entry.first_block, code))
            {
                print("WARNING: %s cannot be checked, reading the backup failed", title.c_str());
                return;
            }

            print("WARNING: %s should be at %07lX with code %s, but the code there is %s",
                  title.c_str(),
                  block_address(entry.first_block),
                  code_text(entry.code).c_str(),
                  code_text(code).c_str());

            // Shows a wrong bank or a moved game.
            for (int block = 0; block < block_count; ++block)
                if (backup.read_game_code(block, code) && code == entry.code)
                    print("  Code %s is at %07lX", code_text(code).c_str(), block_address(block));
        }
    }
}
