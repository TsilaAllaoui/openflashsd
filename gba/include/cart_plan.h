#ifndef CART_PLAN_H
#define CART_PLAN_H

#include <cstdint>

#include "cart_layout.h"
#include "common.h"

namespace openflash
{
    namespace gba
    {
        struct cart_part
        {
            cart_part_kind kind;
            uint32_t address;
            uint32_t size;
        };

        // The changes that the ESP32 wants to make on a multi-game cartridge, see PLAN_CART. The ESP32
        // decides, but this is the last chance to notice a mistake in it, so the GBA checks everything
        // against the list that it read from the cartridge.
        class cart_plan
        {
        private:
            cart_part _parts[max_cart_parts] = {};
            int _count = 0;
            save_patch _patch = save_patch::NO_SAVE;
            cart_action _action = cart_action::RESTORE;
            uint32_t _chosen_game = 0;

            bool installs_safely() const;
            bool erases_safely() const;
            bool removes_right_game(const cart_layout::config &new_list) const;

        public:
            // payload: the whole reply. False when it has another format.
            bool read(const uint8_t *payload, int size);

            // Only call it with a usable game list, unless the action is RESTORE.
            // chosen_game: for ERASE, the save_key of the only game that may go, 0 when it is not known.
            bool is_safe(cart_action action, uint32_t chosen_game = 0);

            // The first bytes that are written to address 0 must pass this, except for RESTORE. Only
            // the new list shows which game an ERASE removes.
            bool accepts_list(const cart_layout::config &new_list) const;
            bool changes_list() const;

            int count() const;
            const cart_part &part(int index) const;
            uint32_t total_size() const;
            save_patch patch() const;
        };
    }
}

#endif // CART_PLAN_H
