#include "cart_plan.h"

#include <cstring>

#include "multi_cart.h"

namespace openflash
{
    namespace gba
    {
        using namespace cart_layout;

        namespace
        {
            constexpr int header_bytes = 3; // Status, save patch, number of parts
            constexpr int part_bytes = 9;

            bool is_list(const cart_part &part)
            {
                return part.kind == cart_part_kind::WRITE && part.address == 0 && part.size == sector_size;
            }

            bool erases(const cart_part &part, uint32_t address, uint32_t size)
            {
                return part.kind == cart_part_kind::ERASE && part.address == address && part.size == size;
            }

            bool on_cartridge(const cart_part &part)
            {
                const bool erase = part.kind == cart_part_kind::ERASE;
                const bool fram = part.address == fram_address && !erase;
                const uint32_t end = fram ? fram_address + fram_size : chip_size;

                return part.address % sector_size == 0 && part.size != 0 && part.size % (erase ? sector_size : 4) == 0
                       && part.address < end && part.size <= end - part.address;
            }
        }

        bool cart_plan::read(const uint8_t *payload, int size)
        {
            _count = size < header_bytes ? 0 : payload[2];

            if (_count == 0 || _count > max_cart_parts || size != header_bytes + _count * part_bytes)
                return false;

            _patch = static_cast<save_patch>(payload[1]);
            payload += header_bytes;

            for (int i = 0; i < _count; ++i, payload += part_bytes)
            {
                if (payload[0] > static_cast<uint8_t>(cart_part_kind::ERASE))
                    return false;

                _parts[i].kind = static_cast<cart_part_kind>(payload[0]);
                std::memcpy(&_parts[i].address, payload + 1, 4);
                std::memcpy(&_parts[i].size, payload + 5, 4);
            }

            return true;
        }

        bool cart_plan::is_safe(cart_action action, uint32_t chosen_game)
        {
            _action = action;
            _chosen_game = chosen_game;
            bool locked = false;

            for (int i = 0; i < _count; ++i)
            {
                const auto &part = _parts[i];
                const bool fram = part.address == fram_address;

                if (!on_cartridge(part))
                    return false;

                // Writing the FRAM locks the mapper, which leaves only the first bank.
                if (locked && !fram && part.address + part.size > bank_size)
                    return false;

                locked = locked || fram;
            }

            switch (action)
            {
                case cart_action::INSTALL:
                    return installs_safely();

                case cart_action::ERASE:
                    return erases_safely();

                default:
                    return true;
            }
        }

        // A new game only uses free blocks. The game list comes last.
        bool cart_plan::installs_safely() const
        {
            for (int i = 0; i + 1 < _count; ++i)
                if (!multi_cart::is_free(_parts[i].address, _parts[i].size))
                    return false;

            return is_list(_parts[_count - 1]);
        }

        // The new list comes first. After it, only the newest save may be cleared. The space of the
        // game is free then, and whoever uses it next erases it.
        bool cart_plan::erases_safely() const
        {
            if (!is_list(_parts[0]))
                return false;

            return _count == 1
                   || (_count == 3 && erases(_parts[1], owner_log_offset, sector_size)
                       && _parts[2].kind == cart_part_kind::WRITE && _parts[2].address == fram_address
                       && _parts[2].size == fram_size);
        }

        bool cart_plan::removes_right_game(const config &new_list) const
        {
            const int index = multi_cart::removed_game(new_list);

            if (index < 0)
                return false;

            const game &removed = multi_cart::get_list().games[index];
            const bool clears_newest_save = _count > 1;

            // The FRAM only holds the save of the game that was played last.
            return (_chosen_game == 0 || save_key(removed) == _chosen_game)
                   && clears_newest_save == (multi_cart::get_active_game() == &removed);
        }
        bool cart_plan::accepts_list(const config &new_list) const
        {
            switch (_action)
            {
                case cart_action::INSTALL:
                    return multi_cart::adds_one_game(new_list);

                case cart_action::ERASE:
                    return removes_right_game(new_list);

                default:
                    return true;
            }
        }

        bool cart_plan::changes_list() const
        {
            return _action != cart_action::RESTORE;
        }

        int cart_plan::count() const
        {
            return _count;
        }

        const cart_part &cart_plan::part(int index) const
        {
            return _parts[index];
        }

        uint32_t cart_plan::total_size() const
        {
            uint32_t total = 0;

            for (int i = 0; i < _count; ++i)
                total += _parts[i].size;

            return total;
        }

        save_patch cart_plan::patch() const
        {
            return _patch;
        }
    }
}
