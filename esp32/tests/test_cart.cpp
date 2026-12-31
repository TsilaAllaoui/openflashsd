// Multi-game cartridges: backups, the place of a new game and restoring, with a made-up cartridge.
#include <algorithm>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include <Arduino.h>

#include "cart_manager.h"
#include "made_up_cart.h"
#include "mock_filesystem.h"
#include "terminal.h"

using namespace openflash;
using namespace openflash::esp32;
using namespace openflash::cart_layout;

namespace
{
    // Shows the files of the test instead of a fixed list.
    class backup_card : public mock_filesystem
    {
    public:
        bool exists(const std::string &path) override
        {
            for (const auto &file : files)
                if (file.first == path || file.first.rfind(path + "/", 0) == 0)
                    return true;

            return false;
        }

        bool list_directory(const std::string &path, std::vector<file_entry> &entries) override
        {
            entries.clear();

            for (const auto &file : files)
                if (file.first.rfind(path + "/", 0) == 0)
                    entries.emplace_back(static_cast<uint32_t>(file.second.size()), file_type::NORMAL_FILE, file.first);

            return true;
        }
    };

    bool expect(bool result, const std::string &text)
    {
        if (!result)
            std::cout << "[FAIL] " << text << std::endl;

        return result;
    }

    struct fixture
    {
        backup_card card;
        file_reader reader{card};
        save_patcher patcher{card};
        cart_manager manager{card, reader, patcher};
        terminal console{manager};
        made_up_cart::cart cart;
        std::string last_backup;

        void type(const std::string &text)
        {
            for (char character : text)
                console.feed(character);
        }

        // Writes what the GBA would send for this cartridge. owner: the game that was played last.
        std::string add_backup(const std::vector<int> &blocks = {0, 253, 254}, int owner = 1)
        {
            backup_header header = {};
            header.magic = backup_magic;
            header.version = backup_version;
            header.bytes = sizeof(header);

            if (owner >= 0)
                header.owner_key = save_key(cart.list.games[owner]);

            header.owner_generation = 2;

            for (int block : blocks)
                header.blocks[block / 8] |= static_cast<uint8_t>(1 << (block % 8));

            header.file_size = backup_size(header);
            const auto *start = reinterpret_cast<const uint8_t *>(&header);
            std::vector<uint8_t> file(start, start + sizeof(header));
            const auto add = [&](const std::vector<uint8_t> &source, uint32_t offset, uint32_t size)
            { file.insert(file.end(), source.begin() + offset, source.begin() + offset + size); };

            for (int block = 0; block < block_count; ++block)
                add(cart.chip, block * block_size, sample_size);

            add(cart.fram, 0, fram_size);

            for (int block : blocks)
                add(cart.chip, block * block_size, block_size);

            uint32_t sums[2] = {};

            for (size_t i = 0; i < file.size(); i += 4)
            {
                uint32_t word;
                std::memcpy(&word, &file[i], sizeof(word));
                sums[0] += word;
                sums[1] += sums[0];
            }

            const auto *end = reinterpret_cast<const uint8_t *>(sums);
            file.insert(file.end(), end, end + sizeof(sums));

            const std::string path = manager.new_backup_path();
            card.files[path] = file;
            last_backup = path;
            return path;
        }

        // Runs until the plan is ready, there is a question, or it failed.
        status
        plan(cart_action action, const std::string &game = "", const cart_manager::screen_choice *choice = nullptr)
        {
            const uint32_t size = game.empty() ? 0 : static_cast<uint32_t>(card.files[game].size());
            auto result = status::NOT_FINISHED_YET;

            for (int i = 0; i < 1000 && result == status::NOT_FINISHED_YET; ++i)
                result = manager.plan(action, game, size, choice);

            return result;
        }

        // What the GBA does before it asks for a plan. Its backup only has the list and the last save.
        void start_process(int owner = 1)
        {
            uint8_t bytes[4] = {};
            manager.open_cart(1, 1, bytes);
            manager.backup_finished(add_backup({0}, owner));
        }

        status install(const std::string &game)
        {
            start_process();
            return plan(cart_action::INSTALL, game);
        }

        // The first line of the message is its title.
        bool stopped_with(const std::string &title)
        {
            const std::string &error = manager.get_error();
            return expect(error.substr(0, error.find('\n')) == title && error.size() <= max_message_size,
                          "expected '" + title + "', got '" + error + "'");
        }

        bool fails(const std::string &game, const std::string &title)
        {
            return expect(install(game) == status::ERROR, "expected '" + title + "'") && stopped_with(title);
        }

        // Follows the plan as the GBA does.
        bool write_parts()
        {
            for (const auto &part : manager.get_plan().parts)
            {
                if (part.kind == cart_part_kind::ERASE)
                {
                    std::fill_n(cart.chip.begin() + part.address, part.size, 0xFF);
                    continue;
                }

                for (uint32_t i = 0; i < part.size; i += 4096)
                {
                    uint8_t data[4096];
                    const uint32_t size = std::min<uint32_t>(4096, part.size - i);

                    if (!manager.read(part.address + i, data, size))
                        return false;

                    auto &target = part.address >= fram_address ? cart.fram : cart.chip;
                    std::copy_n(data, size, target.begin() + (part.address % chip_size) + i);
                }
            }

            return true;
        }
    };

    // The smallest SRAM game: start instruction, save library name, address of the interrupt handler.
    std::vector<uint8_t> sram_game(uint32_t size)
    {
        std::vector<uint8_t> rom(size, 0);
        const std::string library = "SRAM_V113";
        const uint32_t entry = 0xEA00002E;
        const uint32_t irq = 0x03007FFC;
        std::memcpy(&rom[0], &entry, 4);
        std::memcpy(&rom[0xAC], "NEWE", 4);
        std::copy(library.begin(), library.end(), rom.begin() + 0x4000);
        std::memcpy(&rom[0x5000], &irq, 4);
        return rom;
    }

    bool test_install()
    {
        std::cout << "[TEST] New game on a cartridge with others" << std::endl;

        fixture test;
        const auto old = test.cart;
        test.card.files["/New Game (USA).gba"] = sram_game(0x50000);

        if (!expect(test.install("/New Game (USA).gba") == status::OK, "plan: " + test.manager.get_error()))
            return false;

        const auto &plan = test.manager.get_plan();

        // The list is one write at the end, so the old games stay usable until then.
        if (!expect(plan.patch == save_patch::SAVE_AUTOMATICALLY && plan.parts.size() == 4, "patch and parts")
            || !expect(plan.parts.back().address == 0 && plan.parts.back().size == sector_size, "the list comes last")
            || !expect(test.write_parts(), "read the new content"))
            return false;

        config list;
        std::memcpy(&list, &test.cart.chip[config_offset], sizeof(list));
        const game &entry = list.games[3];
        const uint8_t vault = list.saves.vault[3];

        // The smallest gap is the last block. It cannot hold saves, so those go before the other vaults.
        if (!expect(check_config(list) == check::OK && list.count == 4, "list")
            || !expect(entry.first_block == 255 && entry.blocks == 1 && vault == 252, "place")
            || !expect(list.saves.save_class[3] == class_sram && std::string(entry.title) == "New Game", "entry")
            || !expect(std::memcmp(list.games, old.list.games, 3 * sizeof(game)) == 0, "other entries"))
            return false;

        const vault_record record = new_vault(entry, class_sram);
        name_table names;
        std::memcpy(&names, &test.cart.chip[names_offset], sizeof(names));

        if (!expect(std::memcmp(&test.cart.chip[vault * block_size], &record, sizeof(record)) == 0, "vault")
            || !expect(names.names[3].tag == save_key(entry) && std::string(names.names[3].text) == "NEW GAME (USA)",
                       "long name")
            || !expect(std::memcmp(&names, &old.names, 8 + 3 * sizeof(long_name)) == 0, "other names"))
            return false;

        for (int block = 1; block < block_count; ++block)
            if (block != 255 && block != vault
                && !expect(std::memcmp(&test.cart.chip[block * block_size], &old.chip[block * block_size], block_size)
                               == 0,
                           "other blocks"))
                return false;

        // Of the menu, only the list and the names may change.
        auto menu = test.cart.chip;
        std::copy_n(old.chip.begin() + config_offset, sizeof(config), menu.begin() + config_offset);
        std::copy_n(old.chip.begin() + names_offset, sizeof(name_table), menu.begin() + names_offset);

        return expect(std::equal(menu.begin(), menu.begin() + block_size, old.chip.begin()), "menu code")
               && test.fails("/New Game (USA).gba", "Already on cart");
    }

    bool test_refused()
    {
        std::cout << "[TEST] Cartridges that must not be changed" << std::endl;

        fixture test;
        const std::string game = "/Game.gba";
        const auto old = test.cart;
        test.card.files[game] = sram_game(0x50000);
        test.card.files["/big.gba"] = sram_game(bank_size);

        // Only the third bank is empty.
        if (!expect(test.install("/big.gba") == status::OK
                        && test.manager.get_plan().parts[test.manager.get_plan().parts.size() - 2].address
                               == 2 * bank_size,
                    "a whole bank for the big game"))
            return false;

        test.card.files["/big.gba"].resize(bank_size + 4);

        if (!test.fails("/big.gba", "ROM is too big"))
            return false;

        test.cart.list.count = 99;
        test.cart.write_menu();

        if (!test.fails(game, "Game list damaged"))
            return false;

        test.cart.list = old.list;
        std::memcpy(test.cart.list.pending, "ADD1", 4);
        test.cart.write_menu();

        if (!test.fails(game, "Unfinished work"))
            return false;

        // Writing the menu was interrupted after the list.
        test.cart.list = old.list;
        test.cart.write_menu();
        std::fill_n(test.cart.chip.begin() + names_offset + 100, sector_size - names_offset - 100, 0xFF);

        if (!test.fails(game, "Game list damaged"))
            return false;

        // The list is fine, but another chip content was read: here the second bank instead of the first.
        test.cart.write_menu();
        std::copy_n(old.chip.begin() + 64 * block_size, sample_size, test.cart.chip.begin() + 8 * block_size);
        std::copy_n(old.chip.begin() + 8 * block_size, sample_size, test.cart.chip.begin() + 100 * block_size);
        std::fill_n(test.cart.chip.begin() + 16 * block_size, sample_size, 0xFF);
        const std::string first = "WARNING: FIRST should be at 0400000 with code ABCE, but the code there is DEFE\n"
                                  "  Code ABCE is at 3200000\n";
        const std::string
            third = "WARNING: THIRD should be at 0800000 with code GHIE, but the code there is FFFFFFFF\n";
        Serial.text.clear();

        if (!test.fails(game, "List doesn't match")
            || !expect(Serial.text.find(first) != std::string::npos, "the terminal names the game: " + Serial.text))
            return false;

        Serial.text.clear();
        test.type("cart list\n");

        if (!expect(Serial.text.find(first) != std::string::npos && Serial.text.find(third) != std::string::npos
                        && Serial.text.find("WARNING: SECOND") == std::string::npos,
                    "all wrong games: " + Serial.text))
            return false;

        test.cart = old;
        const std::string path = test.add_backup();
        test.card.files[path][fram_offset + 5] ^= 1;
        test.manager.forget_plan();
        test.manager.backup_finished(path);
        return expect(test.plan(cart_action::INSTALL, game) == status::ERROR && test.stopped_with("Backup is damaged"),
                      "damaged backup");
    }

    bool test_restore()
    {
        std::cout << "[TEST] Restore from the terminal" << std::endl;

        fixture test;
        const auto old = test.cart;
        const std::string first = test.add_backup();

        const auto start = [&test](const std::string &line)
        {
            test.type(line);
            const cart_job job = test.manager.take_job();
            uint8_t bytes[4] = {};
            test.manager.open_cart(1, 1, bytes);
            test.manager.backup_finished(test.add_backup());
            const bool all = line.find("restore all") != std::string::npos;
            return job == (all ? cart_job::FULL_RESTORE : cart_job::RESTORE)
                   && test.manager.take_job() == cart_job::NONE
                   && test.plan(cart_action::RESTORE) == status::NOT_FINISHED_YET; // Waits for the answer
        };

        // The menu is lost. The backup of this state is newer, but has no usable list.
        std::fill_n(test.cart.chip.begin(), sector_size, 0xFF);
        test.add_backup();

        if (!expect(start("cart restore menu\n"), "question before restoring"))
            return false;

        test.type("no\n");

        if (!expect(test.plan(cart_action::RESTORE) == status::ERROR && test.stopped_with("Stopped"), "answer no")
            || !expect(start("cart restore menu\n"), "question before restoring"))
            return false;

        test.type("yes\n");

        if (!expect(test.plan(cart_action::RESTORE) == status::OK && test.manager.get_plan().parts.size() == 1,
                    "only the menu")
            || !expect(test.write_parts() && test.cart.chip == old.chip, "menu as before"))
            return false;

        // Everything that a backup of the list and the saves holds.
        std::fill_n(test.cart.chip.begin(), block_size, 0x55);
        std::fill_n(test.cart.chip.begin() + 253 * block_size, 2 * block_size, 0x55);
        std::fill(test.cart.fram.begin(), test.cart.fram.end(), 0x55);

        if (!expect(start("cart restore all " + first.substr(first.rfind('/') + 1) + "\r\n"),
                    "question before restoring"))
            return false;

        test.type("yes\n");

        if (!expect(test.plan(cart_action::RESTORE) == status::OK, "plan"))
            return false;

        // Until the end, the menu must not think that the FRAM belongs to a game.
        const auto &plan = test.manager.get_plan();

        return expect(plan.parts.front().kind == cart_part_kind::ERASE && plan.parts.front().address == owner_log_offset
                          && plan.parts.back().address == owner_log_offset,
                      "owner log last")
               && expect(test.write_parts() && test.cart.chip == old.chip && test.cart.fram == old.fram, "as before");
    }

    // The same jobs, chosen on the screen of the GBA. The terminal must not be needed.
    bool test_screen()
    {
        std::cout << "[TEST] Restore and erase from the screen" << std::endl;

        fixture test;
        const auto old = test.cart;
        cart_manager::screen_choice choice;
        choice.backup_path = test.add_backup();

        // Restoring exactly this state.
        test.start_process();

        if (!expect(test.plan(cart_action::RESTORE, "", &choice) == status::NOT_FINISHED_YET
                        && test.manager.get_plan_state() == plan_state::WAITING_FOR_ANSWER
                        && test.manager.get_question() == "Restore layout?\nAll games stay.",
                    "question: " + test.manager.get_question()))
            return false;

        // An answer in the terminal does not count.
        test.type("yes\n");

        if (!expect(test.plan(cart_action::RESTORE, "", &choice) == status::NOT_FINISHED_YET, "still waiting"))
            return false;

        choice.confirmed = true;

        // The GBA may repeat a request.
        if (!expect(test.plan(cart_action::RESTORE, "", &choice) == status::OK
                        && test.plan(cart_action::RESTORE, "", &choice) == status::OK
                        && test.manager.get_plan().parts.size() == 1,
                    "only the list"))
            return false;

        // The file has one game less than the cartridge, and one of its games is gone.
        fixture changed;
        cart_list list;
        list.layout = changed.cart.list;
        list.names = changed.cart.names;
        list.remove(1);
        changed.cart.list = list.layout;
        changed.cart.names = list.names;
        changed.cart.write_menu();
        choice.backup_path = changed.add_backup();
        choice.confirmed = false;
        changed.cart = old;
        std::fill_n(changed.cart.chip.begin() + 8 * block_size, sample_size, 0xFF);
        changed.start_process();

        if (!expect(changed.plan(cart_action::RESTORE, "", &choice) == status::NOT_FINISHED_YET
                        && changed.manager.get_question() == "Restore layout?\nGames removed: 1\nIncomplete games: 1",
                    "warnings: " + changed.manager.get_question()))
            return false;

        changed.start_process();
        choice.everything = true;

        if (!expect(changed.plan(cart_action::RESTORE, "", &choice) == status::NOT_FINISHED_YET
                        && changed.manager.get_question()
                               == "Restore all?\nGames removed: 1\nIncomplete games: 1\nAll saves go back."
                        && changed.manager.get_question().size() <= max_message_size,
                    "warnings: " + changed.manager.get_question()))
            return false;

        choice.backup_path = "/backup/cart/missing.ofc";
        test.start_process();

        if (!expect(test.plan(cart_action::RESTORE, "", &choice) == status::ERROR
                        && test.stopped_with("Backup is damaged"),
                    "missing file"))
            return false;

        // The GBA asks before the backup, so an erase arrives confirmed.
        choice = cart_manager::screen_choice();
        choice.confirmed = true;
        choice.game_key = save_key(old.list.games[0]);
        test.start_process();

        if (!expect(test.plan(cart_action::ERASE, "", &choice) == status::OK, "erase: " + test.manager.get_error())
            || !expect(test.write_parts()
                           && std::memcmp(&test.cart.chip[config_offset + offsetof(config, games)],
                                          old.list.games + 1,
                                          2 * sizeof(game))
                                  == 0,
                       "the first game is gone"))
            return false;

        // The same game again.
        test.start_process();
        return expect(test.plan(cart_action::ERASE, "", &choice) == status::ERROR
                          && test.stopped_with("Game not found"),
                      "unknown game");
    }

    // Two single blocks are free and the last one cannot hold saves, so the game must go there.
    bool test_full_chip()
    {
        std::cout << "[TEST] Two free blocks" << std::endl;

        fixture test;
        test.cart.add_game("A", 1, 4, 4, class_none, 0xFF);
        test.cart.add_game("B", 2, 2, 2, class_none, 0xFF);
        test.cart.add_game("C", 3, 18, 2, class_none, 0xFF);
        test.cart.add_game("D", 4, 20, 4, class_none, 0xFF);
        test.cart.add_game("E", 5, 24, 8, class_none, 0xFF);
        test.cart.add_game("F", 6, 32, 32, class_none, 0xFF);
        test.cart.add_game("G", 7, 68, 4, class_none, 0xFF);
        test.cart.add_game("H", 8, 72, 8, class_none, 0xFF);
        test.cart.add_game("I", 9, 80, 16, class_none, 0xFF);
        test.cart.add_game("J", 10, 96, 32, class_none, 0xFF);
        test.cart.add_game("K", 11, 128, 64, class_none, 0xFF);
        test.cart.add_game("L", 12, 192, 32, class_none, 0xFF);
        test.cart.add_game("M", 13, 224, 16, class_none, 0xFF);
        test.cart.add_game("N", 14, 240, 8, class_none, 0xFF);
        test.cart.add_game("O", 15, 248, 4, class_none, 0xFF);
        test.cart.add_game("P", 16, 252, 1, class_none, 0xFF);
        test.cart.write_menu();
        test.card.files["/small.gba"] = sram_game(0x50000);
        test.card.files["/large.gba"] = sram_game(0x90000);

        return expect(test.install("/small.gba") == status::OK, "place: " + test.manager.get_error())
               && expect(test.manager.get_plan().parts[0].address == block_size
                             && test.manager.get_plan().parts[2].address == 255 * block_size,
                         "game in the last block, saves in the other one")
               && test.fails("/large.gba", "Cart is full")
               && expect(test.manager.get_error().find("Needs 1 MB in one\npiece, free: 512 KB") != std::string::npos,
                         "sizes: " + test.manager.get_error());
    }

    // Starts "cart erase" as the GBA does. The list of games is on the terminal afterwards.
    bool start_erase(fixture &test)
    {
        Serial.text.clear();
        test.type("cart erase\n");
        const bool delivered = test.manager.take_job() == cart_job::ERASE;
        test.start_process();
        return expect(delivered && test.plan(cart_action::ERASE) == status::NOT_FINISHED_YET
                          && test.manager.get_plan_state() == plan_state::WAITING_FOR_ANSWER,
                      "question before erasing");
    }

    bool erase_game(fixture &test, int number)
    {
        if (!start_erase(test))
            return false;

        test.type(std::to_string(number) + "\n");

        if (!expect(test.plan(cart_action::ERASE) == status::NOT_FINISHED_YET, "second question"))
            return false;

        test.type("yes\n");
        return expect(test.plan(cart_action::ERASE) == status::OK, "plan: " + test.manager.get_error())
               && expect(test.manager.get_plan().parts.front().address == 0, "the list comes first")
               && expect(test.write_parts(), "read the new content");
    }

    // Everything except the list and the owner log is as before.
    bool only_changed_menu(const fixture &test, const made_up_cart::cart &old)
    {
        return std::equal(test.cart.chip.begin() + block_size, test.cart.chip.end(), old.chip.begin() + block_size);
    }

    bool test_erase()
    {
        std::cout << "[TEST] Erase a game" << std::endl;

        // The save of this game is in its vault only.
        fixture test;
        const auto old = test.cart;

        if (!erase_game(test, 1))
            return false;

        config list;
        name_table names;
        std::memcpy(&list, &test.cart.chip[config_offset], sizeof(list));
        std::memcpy(&names, &test.cart.chip[names_offset], sizeof(names));

        if (!expect(check_config(list) == check::OK && list.count == 2, "list without the game")
            || !expect(std::memcmp(list.games, old.list.games + 1, 2 * sizeof(game)) == 0, "other entries")
            || !expect(list.saves.vault[0] == 253 && list.saves.vault[1] == 0xFF && list.saves.vault[2] == 0xFF,
                       "other vaults")
            || !expect(std::memcmp(names.names, old.names.names + 1, 3 * sizeof(long_name)) == 0, "other names")
            || !expect(list.reclaimed.blocks[0] == 0x0000FF00 && list.reclaimed.blocks[7] == 1u << 30, "free space")
            || !expect(free_blocks(list) == free_blocks(old.list) + 9, "size of the free space")
            || !expect(only_changed_menu(test, old), "other games and saves")
            || !expect(test.cart.fram == old.fram, "the FRAM belongs to another game")
            || !expect(std::memcmp(&test.cart.chip[owner_log_offset], &old.chip[owner_log_offset], sector_size) == 0,
                       "owner log"))
            return false;

        // The space can be used again.
        test.cart.list = list;
        test.cart.names = names;
        test.card.files["/again.gba"] = sram_game(8 * block_size);

        if (!expect(test.install("/again.gba") == status::OK
                        && test.manager.get_plan().parts[0].address == 254 * block_size
                        && test.manager.get_plan().parts[2].address == 8 * block_size,
                    "same place again")
            || !expect(test.write_parts(), "install"))
            return false;

        std::memcpy(&list, &test.cart.chip[config_offset], sizeof(list));

        if (!expect(check_config(list) == check::OK && list.count == 3 && list.reclaimed.blocks[0] == 0
                        && list.reclaimed.blocks[7] == 0,
                    "space in use again"))
            return false;

        // This one was played last, so its newest save is in the FRAM.
        fixture active;

        if (!erase_game(active, 2))
            return false;

        std::memcpy(&list, &active.cart.chip[config_offset], sizeof(list));
        return expect(list.count == 2 && std::memcmp(&list.games[0], &old.list.games[0], sizeof(game)) == 0
                          && std::memcmp(&list.games[1], &old.list.games[2], sizeof(game)) == 0,
                      "first and third game stay")
               && expect(only_changed_menu(active, old), "other games and saves")
               && expect(std::all_of(active.cart.chip.begin() + owner_log_offset,
                                     active.cart.chip.begin() + owner_log_offset + sector_size,
                                     [](uint8_t value) { return value == 0xFF; })
                             && std::all_of(active.cart.fram.begin(),
                                            active.cart.fram.end(),
                                            [](uint8_t value) { return value == 0xFF; }),
                         "newest save");
    }

    // The backup before an erase is small, but it must be enough to undo it.
    bool test_undo_erase()
    {
        std::cout << "[TEST] Undo an erase with its quick backup" << std::endl;

        fixture test;
        const auto old = test.cart;
        cart_manager::screen_choice choice;
        choice.confirmed = true;
        choice.game_key = save_key(old.list.games[1]);
        test.start_process();
        const std::string quick = test.last_backup;

        if (!expect(test.plan(cart_action::ERASE, "", &choice) == status::OK && test.write_parts()
                        && test.cart.fram != old.fram,
                    "erase the last game"))
            return false;

        choice = cart_manager::screen_choice();
        choice.everything = true;
        choice.backup_path = quick;
        test.start_process(-1);

        if (!expect(test.plan(cart_action::RESTORE, "", &choice) == status::NOT_FINISHED_YET
                        && test.manager.get_question() == "Restore all?\nLast save goes back.",
                    "question: " + test.manager.get_question()))
            return false;

        choice.confirmed = true;

        if (!expect(test.plan(cart_action::RESTORE, "", &choice) == status::OK && test.write_parts()
                        && test.cart.chip == old.chip && test.cart.fram == old.fram,
                    "game and save are back"))
            return false;

        // Another game was played since, so its newest save is in the FRAM.
        test.start_process(0);
        return expect(test.plan(cart_action::RESTORE, "", &choice) == status::ERROR
                          && test.stopped_with("Backup too small"),
                      "a newer save must stay");
    }

    bool test_erase_answers()
    {
        std::cout << "[TEST] Questions before a game is erased" << std::endl;

        fixture test;

        if (!start_erase(test)
            || !expect(Serial.text.find(" 1 FIRST") != std::string::npos
                           && Serial.text.find("Type the number") != std::string::npos,
                       "list of games: " + Serial.text))
            return false;

        // Neither a wrong number nor an early yes may go on.
        for (const char *line : {"0\n", "4\n", "999\n", "yes\n", "1 2\n", "one\n"})
        {
            test.type(line);

            if (!expect(test.plan(cart_action::ERASE) == status::NOT_FINISHED_YET && !test.manager.ready(), line))
                return false;
        }

        Serial.text.clear();
        test.type("3\n");
        test.plan(cart_action::ERASE);

        if (!expect(Serial.text.find("THIRD will be erased") != std::string::npos, "names the game: " + Serial.text))
            return false;

        test.type("no\n");

        if (!expect(test.plan(cart_action::ERASE) == status::ERROR && test.stopped_with("Stopped"), "answer no")
            || !start_erase(test))
            return false;

        test.type("no\n");

        if (!expect(test.plan(cart_action::ERASE) == status::ERROR && test.stopped_with("Stopped"), "no number"))
            return false;

        // A list that does not describe the chip could erase something else.
        std::fill_n(test.cart.chip.begin() + 8 * block_size, sample_size, 0);
        test.start_process();

        if (!expect(test.plan(cart_action::ERASE) == status::ERROR && test.stopped_with("List doesn't match"),
                    "wrong list"))
            return false;

        fixture empty;
        empty.cart.list.count = 0;
        std::memset(empty.cart.list.saves.save_class, 0, max_games);
        std::memset(empty.cart.list.saves.vault, 0xFF, max_games);
        empty.cart.write_menu();
        empty.start_process();
        return expect(empty.plan(cart_action::ERASE) == status::ERROR && empty.stopped_with("No games"), "no games");
    }

    // The bytes that the mapper overwrites are kept until a process has finished.
    bool test_interrupted()
    {
        std::cout << "[TEST] Save bytes after an interrupted process" << std::endl;

        fixture test;
        uint8_t bytes[4] = {1, 2, 3, 4};
        uint8_t wrong[4] = {0x30, 0x40, 0, 0};
        uint8_t other[4] = {0x30, 0x40, 0, 0};
        uint8_t closed[4] = {0x30, 0x40, 0, 0};

        bool success = expect(test.manager.open_cart(7, 1, bytes) && bytes[0] == 1, "first process")
                       && expect(test.manager.open_cart(7, 1, wrong) && std::memcmp(wrong, bytes, 4) == 0,
                                 "right bytes again")
                       && expect(test.manager.open_cart(7, 2, other) && other[0] == 0x30,
                                 "another game was started since");

        test.manager.close_cart();
        return success && expect(test.manager.open_cart(7, 1, closed) && closed[0] == 0x30, "finished process");
    }

    // tst r0, #0x2000; bne here. And the start code that enables this interrupt.
    bool test_game_fixes()
    {
        std::cout << "[TEST] Interrupt of the cartridge" << std::endl;

        backup_card card;
        game_fixes fixes;
        auto &rom = card.files["/game.gba"];
        rom = sram_game(0x10000);
        const uint32_t handler[2] = {0xE3100A02, 0x1AFFFFFE};
        const uint16_t code[4] = {0x4901, 0x4802, 0x8008, 0x4770}; // ldr r1; ldr r0; strh r0, [r1]; bx lr
        const uint32_t constants[2] = {0x04000200, 0x00002001};
        std::memcpy(&rom[0x200], handler, sizeof(handler));
        std::memcpy(&rom[0x1000], code, sizeof(code));
        std::memcpy(&rom[0x1008], constants, sizeof(constants));

        const auto fixed = [&]
        {
            uint32_t size = 0;
            auto result = rom;

            if (card.open_file("/game.gba", size) && fixes.find(card, size, rom.data()))
                fixes.apply(0, result.data(), size);

            return result;
        };

        auto wanted = rom;
        wanted[0x100D] = 0;

        if (!expect(fixed() == wanted, "interrupt disabled"))
            return false;

        // Another instruction needs the same constant.
        rom[0x1007] = 0x48;
        rom[0x1006] = 0x01;

        if (!expect(fixed() == rom, "a shared constant stays"))
            return false;

        std::memcpy(&rom[0x1006], &code[3], 2);
        rom[0x200] = 1;
        return expect(fixed() == rom, "games that do not stop stay as they are");
    }
}

int main()
{
    const bool success = test_install() && test_refused() && test_full_chip() && test_restore() && test_erase() && test_undo_erase()
                         && test_screen() && test_erase_answers() && test_interrupted() && test_game_fixes();
    std::cout << (success ? "Cartridge tests passed" : "Cartridge tests FAILED") << std::endl;
    return success ? 0 : 1;
}
