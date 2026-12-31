#ifndef CART_MESSAGES_H
#define CART_MESSAGES_H

#include "common.h"

namespace openflash
{
    // Messages about multi-game cartridges that both sides need. The GBA finds most reasons before it
    // spends a minute on the safety backup. The ESP32 decides at the end. See max_message_size.
    namespace cart_messages
    {
        constexpr char list_damaged[] = "Game list damaged\nIn the main menu:\nPress L: Restore Cart";
        constexpr char list_unfinished[] = "Unfinished work\nFinish it in GBABR,\nthen try again.";
        constexpr char list_full[] = "Game list is full\nThe limit is 32. In\nthe main menu:\nPress L: Erase Game";
        constexpr char rom_too_big[] = "ROM is too big\nThis cartridge takes\n32 MB for one game.";
        constexpr char already_on_cart[] = "Already on cart\nErase it first. In\nthe main menu:\nPress L: Erase Game";
        constexpr char no_space_for_save[] = "Cart is full\nNo space for a save.\nPress L: Erase Game";

        // The sizes are numbers of blocks with 512 KiB, see cart_layout.h.
        inline void write_cart_full(char (&output)[max_message_size + 1], int needed_blocks, int largest_blocks)
        {
            int size = 0;

            const auto add = [&](const char *text)
            {
                while (*text && size < max_message_size)
                    output[size++] = *text++;
            };

            const auto add_size = [&](int blocks)
            {
                if (blocks == 1)
                {
                    add("512 KB");
                    return;
                }

                const int megabytes = blocks / 2; // A game never has more than 32
                const char digits[] = {static_cast<char>('0' + megabytes / 10),
                                       static_cast<char>('0' + megabytes % 10),
                                       0};
                add(megabytes < 10 ? digits + 1 : digits);
                add(" MB");
            };

            add("Cart is full\nNeeds ");
            add_size(needed_blocks);
            add(" in one\npiece, free: ");
            add_size(largest_blocks);
            add("\nPress L: Erase Game");
            output[size] = 0;
        }
    }
}

#endif // CART_MESSAGES_H
