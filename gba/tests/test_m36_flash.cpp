// Runs the real M36 driver against the chip model of GBAVirtualCart.
#include <cstring>
#include <filesystem>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "cart_bus.h"
#include "cart_content.h"
#include "m36_flash.h"

using namespace openflash::gba;

namespace
{
    m36_flash chip;
    int refused_commands = 0;

    void count_refused_commands(void *, const char *name, uint32_t address, uint32_t, uint32_t value, uint32_t)
    {
        const std::string event = name;

        if (event == "INVALID_NOR_SEQUENCE" || event == "NOR_PROTECT_REJECT")
        {
            std::cout << "  " << event << " at " << std::hex << address << ", value " << value << std::dec << std::endl;
            ++refused_commands;
        }
    }

    bool check(bool result, const char *text)
    {
        if (!result)
            std::cout << "[FAIL] " << text << std::endl;

        return result;
    }

    std::vector<uint32_t> random_data(int size, unsigned seed)
    {
        std::mt19937 random(seed);
        std::vector<uint32_t> data(size / 4);

        for (auto &word : data)
            word = random();

        return data;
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

    bool chip_holds(uint32_t offset, const std::vector<uint32_t> &data)
    {
        return std::memcmp(gbavc_nor_data(cart_bus::cart) + offset, data.data(), data.size() * 4) == 0;
    }

    bool test_geometry()
    {
        const uint32_t size = chip.info().size;
        int blocks = 0;

        for (uint32_t offset = 0; offset < size; offset = chip.find_block(offset).end)
            ++blocks;

        return check(blocks == 131, "131 blocks")
               && check(chip.find_block(0xFDFFFF).start == 0xFC0000 && chip.find_block(0xFDFFFF).end == 0xFE0000, "last 128 KiB block")
               && check(chip.find_block(0xFE8004).start == 0xFE8000 && chip.find_block(0xFFFFFC).end == size, "32 KiB blocks");
    }

    bool test_program(uint32_t offset, int size, unsigned seed, bool safe_writes = false)
    {
        chip.detect(); // Back to large writes

        if (safe_writes)
            chip.use_safe_writes();

        const auto data = random_data(size, seed);
        const std::vector<uint32_t> blank(data.size(), 0xFFFFFFFF);

        cart_content::checksum expected;
        cart_content::add_to_checksum(expected, data.data(), size);

        return check(erase(offset), "erase") && check(cart_content::is_blank(offset, size), "is blank")
               && check(cart_content::compare(offset, data.data(), size) == cart_content::state::BLANK, "blank after erase")
               && check(cart_content::compare(offset, blank.data(), size) == cart_content::state::SAME, "blank data")
               && check(chip.program(offset, data.data(), size), "program") && check(chip_holds(offset, data), "content")
               && check(cart_content::compare(offset, data.data(), size) == cart_content::state::SAME, "same after program")
               && check(!cart_content::is_blank(offset, size), "not blank after program")
               && check(cart_content::compare(offset, blank.data(), size) == cart_content::state::DIFFERENT, "different data")
               && check(cart_content::get_checksum(offset, size) == expected, "checksum");
    }

    // Zeros at the end of a 64 KiB half, where some cartridges lose them.
    bool test_swallowed_zeros()
    {
        std::vector<uint32_t> data(0x20000 / 4, 0);

        chip.detect();
        cart_bus::swallow_zeros = true;
        const bool result = check(erase(0x40000), "erase")
                            && check(chip.program(0x40000, data.data(), 0x20000), "program with lost zeros")
                            && check(chip_holds(0x40000, data), "repaired zeros");
        cart_bus::swallow_zeros = false;
        return result;
    }

    bool test_chip_without_erase()
    {
        const auto data = random_data(64, 7);
        const auto other = random_data(64, 8);

        return check(erase(0x60000), "erase") && check(chip.program(0x60000, data.data(), 64), "first program")
               && check(!chip.program(0x60000, other.data(), 64), "programming over old data must fail");
    }

    // The end of the first file that failed on a real cartridge: 1764 bytes, so the last write
    // holds 2 half-words. No write may be shorter than a whole buffer.
    bool test_file_end()
    {
        cart_bus::partial_writes = 0;
        cart_bus::partial_writes_fail = true;
        const bool result = test_program(0xA0000, 1764, 9) && test_program(0xA0000, 1764, 10, true)
                            && check(cart_bus::partial_writes == 0, "only whole buffers");
        cart_bus::partial_writes_fail = false;
        return result;
    }

    // Any single write can fail without changing the cartridge. The result must still be right.
    bool test_failed_writes()
    {
        const auto data = random_data(1024, 11);
        chip.detect();

        for (int number = 1; number <= 16; ++number)
        {
            if (!check(erase(0xC0000), "erase"))
                return false;

            cart_bus::failing_write = number;

            if (!check(chip.program(0xC0000, data.data(), 1024), "repeat a failed write")
                || !check(cart_bus::failing_write == 0, "a write must have failed")
                || !check(chip_holds(0xC0000, data), "content after a failed write"))
                return false;
        }

        return true;
    }

    // The caller then erases the block and uses the small buffer.
    bool test_aliasing()
    {
        const auto data = random_data(4096, 12);
        chip.detect();
        cart_bus::large_writes_alias = true;

        const bool result = check(erase(0xE0000), "erase")
                            && check(!chip.program(0xE0000, data.data(), 4096),
                                     "aliasing must be noticed")
                            && check(chip.get_last_error().wanted != chip.get_last_error().actual, "error details")
                            && test_program(0xE0000, 4096, 12, true);
        cart_bus::large_writes_alias = false;
        return result;
    }

    // Twice the size in the same time only helps when it is really used.
    bool test_write_count()
    {
        cart_bus::write_count = 0;
        const bool large = test_program(0x120000, 0x20000, 13);
        const int large_count = cart_bus::write_count;
        cart_bus::write_count = 0;
        const bool small = test_program(0x120000, 0x20000, 13, true);
        std::cout << "Writes for 128 KiB: " << large_count << " large, " << cart_bus::write_count << " small" << std::endl;
        return large && small && check(large_count < 2100 && cart_bus::write_count < 4150, "number of writes");
    }

    bool test_other_chip(const std::string &profile)
    {
        gbavc_cart *m36 = cart_bus::cart;
        const auto folder = std::filesystem::temp_directory_path() / "openflash_m36_test";
        const std::string nor = (folder / "other.nor").string();
        const std::string fram = (folder / "other.fram").string();
        const std::string events = (folder / "other.log").string();
        const gbavc_config config = {profile.c_str(), nor.c_str(), fram.c_str(), events.c_str(), 1};

        cart_bus::cart = gbavc_create(&config);
        const bool result = check(cart_bus::cart != nullptr, "create other cartridge")
                            && check(!chip.detect(), "other chips must be refused");

        if (cart_bus::cart)
            gbavc_destroy(cart_bus::cart);

        cart_bus::cart = m36;
        return result;
    }
}

int main()
{
    const auto folder = std::filesystem::temp_directory_path() / "openflash_m36_test";
    std::filesystem::create_directories(folder);
    const std::string nor = (folder / "m36.nor").string();
    const std::string fram = (folder / "m36.fram").string();
    const std::string events = (folder / "m36.log").string();
    const gbavc_config config = {"m36", nor.c_str(), fram.c_str(), events.c_str(), 1};

    cart_bus::cart = gbavc_create(&config);

    if (!check(cart_bus::cart != nullptr, "create virtual M36"))
        return 1;

    gbavc_set_event_callback(cart_bus::cart, count_refused_commands, nullptr);

    bool success = test_geometry() && check(chip.detect(), "detect M36") && test_program(0, 0x20000, 1)
                   && test_program(0x100000, 8192, 2)  // Another 1 MiB bank
                   && test_program(0xFE8000, 0x8000, 3) // A small block
                   && test_program(0x203F8, 1016, 4)    // Unaligned to the buffer, as sent over the UART
                   && test_program(0x80000, 4, 5) && test_swallowed_zeros()
                   && test_program(0x80000, 0x20000, 6, true)
                   && test_file_end() && test_write_count() && test_failed_writes()
                   && check(refused_commands == 0, "no refused command") && test_aliasing() && test_chip_without_erase();

    for (size_t i = 0; i < gbavc_profile_count() && success; ++i)
        if (std::string(gbavc_profile_at(i)->key) != "m36")
            success = test_other_chip(gbavc_profile_at(i)->key);

    gbavc_destroy(cart_bus::cart);
    std::filesystem::remove_all(folder);
    std::cout << (success ? "M36 flash tests passed" : "M36 flash tests FAILED") << std::endl;
    return success ? 0 : 1;
}
