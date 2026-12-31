// Runs the real S29GL01GS driver and the code for multi-game cartridges against GBAVirtualCart.
#include <cstring>
#include <filesystem>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "cart_bus.h"
#include "cart_content.h"
#include "cart_plan.h"
#include "made_up_cart.h"
#include "multi_cart.h"
#include "s29_flash.h"

using namespace openflash::gba;
using namespace openflash::cart_layout;

namespace
{
    s29_flash chip;
    int refused_commands = 0;
    uint8_t *nor = nullptr;
    uint8_t *fram = nullptr;

    void count_refused_commands(void *, const char *name, uint32_t address, uint32_t, uint32_t value, uint32_t)
    {
        const std::string event = name;

        if (event == "INVALID_NOR_SEQUENCE" || event == "NOR_PROTECT_REJECT")
        {
            std::cout << "  " << event << " at " << std::hex << address << ", value " << value << std::dec << std::endl;
            ++refused_commands;
        }
    }

    bool expect(bool result, const char *text)
    {
        if (!result)
            std::cout << "[FAIL] " << text << std::endl;

        return result;
    }

    bool erase(uint32_t offset)
    {
        if (!chip.start_erase(offset))
            return false;

        auto status = erase_status::BUSY;

        for (int i = 0; i < 1000 && status == erase_status::BUSY; ++i)
            status = chip.get_erase_status(offset);

        return status == erase_status::DONE;
    }

    bool test_program(uint32_t offset, int size, unsigned seed)
    {
        std::mt19937 random(seed);
        std::vector<uint32_t> data(size / 4);

        for (auto &word : data)
            word = random();

        return expect(erase(offset), "erase")
               && expect(cart_content::is_blank(chip.map(offset), size), "blank after erase")
               && expect(chip.program(offset, data.data(), size), "program")
               && expect(std::memcmp(nor + offset, data.data(), size) == 0, "content")
               && expect(!chip.program(offset, std::vector<uint32_t>(size / 4, 0x12345678).data(), size),
                         "programming over old data must fail");
    }

    // The state is only read, so this can be tested before a session.
    bool test_lists(made_up_cart::cart &cart)
    {
        const std::vector<uint8_t> menu(nor, nor + sector_size);
        const uint32_t owner_key = save_key(cart.list.games[1]);

        const auto load = [&menu]
        {
            const auto result = multi_cart::load();
            std::memcpy(nor, menu.data(), menu.size());
            return result;
        };

        nor[config_offset] ^= 1;
        bool success = expect(load() == multi_cart::state::NOT_FOUND, "no list");

        nor[config_offset + offsetof(config, count)] = 99;
        success = success && expect(load() == multi_cart::state::DAMAGED, "damaged list")
                  && expect(multi_cart::get_owner().key == owner_key && !multi_cart::get_active_game(),
                            "owner without a list");

        std::memcpy(nor + config_offset + offsetof(config, pending), "ADD1", 4);
        success = success && expect(load() == multi_cart::state::UNFINISHED, "unfinished operation");

        // The list is complete, but the end of the sector was not written.
        std::memset(nor + names_offset + 100, 0xFF, sector_size - names_offset - 100);
        success = success && expect(load() == multi_cart::state::DAMAGED, "incomplete menu");

        const auto *active = load() == multi_cart::state::READY ? multi_cart::get_active_game() : nullptr;
        return success && expect(active && save_key(*active) == owner_key, "newest owner is active")
               && expect(multi_cart::get_active_class() == class_flash_128k, "class of the active game");
    }

    bool test_backup(const made_up_cart::cart &cart, multi_cart::backup_content content, int game = -1)
    {
        std::vector<uint32_t> words(multi_cart::prepare_backup(content, game < 0 ? 0 : save_key(cart.list.games[game])) / 4);
        auto *file = reinterpret_cast<uint8_t *>(words.data());
        const uint32_t size = static_cast<uint32_t>(words.size() * 4);

        for (uint32_t i = 0; i < size; i += 4096)
        {
            multi_cart::read_backup(i, file + i, std::min<uint32_t>(4096, size - i));

            if (i == 8 * 4096) // As after a lost reply
                multi_cart::read_backup(i, file + i, 4096);
        }

        const auto &header = *reinterpret_cast<const backup_header *>(file);
        cart_content::checksum sum;
        cart_content::add_to_checksum(sum, words.data(), static_cast<int>(size - trailer_size));

        bool success = expect(header.magic == backup_magic && header.file_size == size && backup_size(header) == size,
                              "header")
                       && expect(header.owner_key == save_key(cart.list.games[1]), "owner")
                       && expect(std::memcmp(&sum, file + size - trailer_size, trailer_size) == 0, "checksum")
                       && expect(std::memcmp(file + fram_offset, cart.fram.data(), fram_size) == 0, "saved game");

        for (int block = 0; block < block_count && success; ++block)
        {
            // The save of the second game is in the FRAM, so its vault holds nothing new.
            const bool wanted = content == multi_cart::backup_content::CHIP || block == 0
                                || (content == multi_cart::backup_content::SAVES && (block == 253 || block == 254))
                                || (game == 0 && block == 254);
            success = expect(has_block(header, block) == wanted, "stored blocks")
                      && expect(std::memcmp(file + samples_offset + block * sample_size,
                                            nor + block * block_size,
                                            sample_size)
                                    == 0,
                                "samples")
                      && (!wanted
                          || expect(std::memcmp(file + backup_block_offset(header, block),
                                                nor + block * block_size,
                                                block_size)
                                        == 0,
                                    "content of a block"));
        }

        return success;
    }

    bool test_second_opinions(const made_up_cart::cart &cart)
    {
        config list = cart.list;
        list.games[3] = list.games[2];
        list.games[3].first_block = 32;
        list.games[3].code++;
        list.count = 4;
        const bool good = multi_cart::adds_one_game(list);

        list.saves.vault[0] = 252;
        list.saves.guard = map_guard(list.saves);
        const bool moved_vault = multi_cart::adds_one_game(list);

        return expect(good, "list with a new game") && expect(!moved_vault, "a moved vault must be refused")
               && expect(!multi_cart::adds_one_game(cart.list), "a list without a new game must be refused")
               && expect(multi_cart::is_free(32 * block_size, 8 * block_size), "free place")
               && expect(!multi_cart::is_free(15 * block_size, 1), "place of a game")
               && expect(!multi_cart::is_free(252 * block_size, 2 * block_size), "place of a vault")
               && expect(!multi_cart::is_free(0, sector_size), "place of the menu")
               && expect(!multi_cart::is_free(chip_size, sector_size), "outside the chip");
    }

    using openflash::cart_action;
    using openflash::cart_part_kind;

    // A reply to PLAN_CART.
    std::vector<uint8_t> make_reply(const std::vector<cart_part> &parts)
    {
        std::vector<uint8_t> reply = {0, 0, static_cast<uint8_t>(parts.size())};

        for (const auto &part : parts)
        {
            reply.push_back(static_cast<uint8_t>(part.kind));

            for (uint32_t value : {part.address, part.size})
                for (int i = 0; i < 4; ++i)
                    reply.push_back(static_cast<uint8_t>(value >> (i * 8)));
        }

        return reply;
    }

    bool is_safe(cart_action action, const std::vector<cart_part> &parts)
    {
        const auto reply = make_reply(parts);
        cart_plan plan;
        return plan.read(reply.data(), static_cast<int>(reply.size())) && plan.is_safe(action);
    }

    bool test_plans(const made_up_cart::cart &cart)
    {
        constexpr auto write = cart_part_kind::WRITE;
        constexpr auto erase = cart_part_kind::ERASE;
        const cart_part list = {write, 0, sector_size};
        const cart_part first = {erase, 8 * block_size, 8 * block_size};
        const cart_part second = {erase, 64 * block_size, 4 * block_size}; // Played last
        const cart_part owner_log = {erase, owner_log_offset, sector_size};
        const cart_part save = {write, fram_address, fram_size};
        const cart_part new_game = {write, 32 * block_size, 1024};

        bool success = expect(is_safe(cart_action::INSTALL, {new_game, list}), "a new game")
                       && expect(!is_safe(cart_action::INSTALL, {list, new_game}), "the list must come last")
                       && expect(!is_safe(cart_action::INSTALL, {first, list}), "a new game over another one")
                       && expect(!is_safe(cart_action::INSTALL, {new_game, save, list}), "a new game changes no save");

        success = success && expect(is_safe(cart_action::ERASE, {list}), "erase a game")
                  && expect(is_safe(cart_action::ERASE, {list, owner_log, save}), "erase the last game")
                  && expect(!is_safe(cart_action::ERASE, {owner_log, list, save}), "the list must come first")
                  && expect(!is_safe(cart_action::ERASE, {list, save, owner_log}), "the FRAM comes last")
                  && expect(!is_safe(cart_action::ERASE, {list, save}), "a save that still has an owner")
                  && expect(!is_safe(cart_action::ERASE, {list, first}), "nothing else is erased")
                  && expect(!is_safe(cart_action::ERASE, {list, owner_log, new_game}), "writing something else");

        success = success && expect(is_safe(cart_action::RESTORE, {owner_log, list, save}), "restore")
                  && expect(!is_safe(cart_action::RESTORE, {save, second}), "a locked mapper")
                  && expect(!is_safe(cart_action::RESTORE, {{write, chip_size - sector_size, sector_size + 4}}),
                            "past the end")
                  && expect(!is_safe(cart_action::RESTORE, {{erase, 4096, sector_size}}), "half a sector");

        // The new list must be the old one without exactly the chosen game.
        const auto without = [&cart](int index)
        {
            config list = cart.list;

            for (int i = index; i < 2; ++i)
            {
                list.games[i] = list.games[i + 1];
                list.saves.save_class[i] = list.saves.save_class[i + 1];
                list.saves.vault[i] = list.saves.vault[i + 1];
            }

            list.saves.save_class[2] = class_none;
            list.saves.vault[2] = 0xFF;
            list.count = 2;
            list.saves.guard = map_guard(list.saves);
            return list;
        };

        const auto accepts = [](const std::vector<cart_part> &parts, uint32_t chosen, const config &new_list)
        {
            const auto reply = make_reply(parts);
            cart_plan plan;
            return plan.read(reply.data(), static_cast<int>(reply.size())) && plan.is_safe(cart_action::ERASE, chosen)
                   && plan.accepts_list(new_list);
        };

        const uint32_t first_key = save_key(cart.list.games[0]);
        const uint32_t second_key = save_key(cart.list.games[1]);
        const std::vector<cart_part> only_list = {list};
        const std::vector<cart_part> with_save = {list, owner_log, save};
        config wrong = without(0);
        wrong.games[0].size -= 4;

        const auto reply = make_reply(only_list);
        cart_plan plan;

        return success && expect(!plan.read(reply.data(), static_cast<int>(reply.size()) - 1), "a plan that was cut off")
               && expect(accepts(only_list, first_key, without(0)), "the chosen game")
               && expect(accepts(only_list, 0, without(2)), "a game that was chosen in the terminal")
               && expect(accepts(with_save, second_key, without(1)), "the chosen game was played last")
               && expect(!accepts(only_list, second_key, without(0)), "another game than the chosen one")
               && expect(!accepts(with_save, first_key, without(0)), "the newest save of another game")
               && expect(!accepts(only_list, second_key, without(1)), "the owner of a game that is gone")
               && expect(!accepts(only_list, first_key, wrong), "another game was changed")
               && expect(!accepts(only_list, first_key, cart.list), "nothing was removed");
    }

    // The bytes of the save that the mapper uses must be right again at the end.
    bool test_session(made_up_cart::cart &cart)
    {
        uint8_t bytes[4];
        multi_cart::get_mapper_bytes(bytes);

        if (!expect(std::memcmp(bytes, &cart.fram[2], 4) == 0, "bytes of the mapper")
            || !expect(multi_cart::start(bytes, true), "start"))
            return false;

        // One free block in each bank, and one that is not at the start of a sector.
        bool success = test_backup(cart, multi_cart::backup_content::LIST)
                       && test_backup(cart, multi_cart::backup_content::LIST, 0)
                       && test_backup(cart, multi_cart::backup_content::LIST, 1)
                       && test_backup(cart, multi_cart::backup_content::SAVES)
                       && test_backup(cart, multi_cart::backup_content::CHIP) && test_second_opinions(cart)
                       && test_plans(cart)
                       && test_program(40 * block_size, sector_size, 1) && test_program(100 * block_size, 8192, 2)
                       && test_program(130 * block_size, 1764, 3) && test_program(200 * block_size, 1024, 4);
        chip.use_safe_writes();
        success = success && test_program(201 * block_size, sector_size, 5)
                  && expect(std::memcmp(fram + 2, bytes, 4) != 0,
                            "the mapper must have changed the save, or this tests nothing");

        return expect(multi_cart::finish(), "finish") && success
               && expect(std::memcmp(fram, cart.fram.data(), fram_size) == 0, "save as before")
               && expect(gbavc_view_base(cart_bus::cart) == 0, "back in the first bank")
               && expect(!multi_cart::start(bytes, true), "only one session until the GBA is turned off")
               && expect(multi_cart::finish(), "finish a refused session");
    }

    bool test_save_restore()
    {
        std::vector<uint8_t> save(fram_size);

        for (uint32_t i = 0; i < fram_size; ++i)
            save[i] = static_cast<uint8_t>(i * 13 + (i >> 5));

        return expect(multi_cart::write_save(0, save.data(), fram_size), "write a save")
               && expect(std::memcmp(fram, save.data(), fram_size) == 0, "both banks and the bytes of the mapper");
    }
}

int main()
{
    const auto folder = std::filesystem::temp_directory_path() / "openflash_s29_test";
    std::filesystem::create_directories(folder);
    const std::string nor_path = (folder / "s29.nor").string();
    const std::string fram_path = (folder / "s29.fram").string();
    const std::string events = (folder / "s29.log").string();
    const gbavc_config settings = {"s29", nor_path.c_str(), fram_path.c_str(), events.c_str(), 1};
    cart_bus::cart = gbavc_create(&settings);

    if (!expect(cart_bus::cart != nullptr, "create virtual S29"))
        return 1;

    gbavc_set_event_callback(cart_bus::cart, count_refused_commands, nullptr);
    nor = gbavc_nor_data(cart_bus::cart);
    fram = gbavc_fram_data(cart_bus::cart);

    made_up_cart::cart cart;
    std::memcpy(nor, cart.chip.data(), chip_size);
    std::memcpy(fram, cart.fram.data(), fram_size);

    // The list is read before anything is known about the chip.
    bool success = test_lists(cart) && expect(chip.detect(), "detect S29") && expect(multi_cart::use(chip), "use S29")
                   && test_session(cart) && test_save_restore() && expect(refused_commands == 0, "no refused command");

    // Only the blocks that were tested may have changed.
    for (int block = 0; block < block_count && success; ++block)
        if (block != 40 && block != 100 && block != 130 && block != 200 && block != 201)
            success = expect(std::memcmp(nor + block * block_size, &cart.chip[block * block_size], block_size) == 0,
                             "everything else unchanged");

    gbavc_destroy(cart_bus::cart);
    std::filesystem::remove_all(folder);
    std::cout << (success ? "S29 flash tests passed" : "S29 flash tests FAILED") << std::endl;
    return success ? 0 : 1;
}
