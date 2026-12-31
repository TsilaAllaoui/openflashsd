#ifndef MESSAGES_H
#define MESSAGES_H

#include "bn_string_view.h"

namespace openflash
{
    namespace gba
    {
        // What the user reads when a process stops, asks or ends. The first line is the title, the others
        // tell what to do. See max_message_size for the size. The ESP32 sends its own ones in this format.
        namespace messages
        {
            // Cartridge
            constexpr bn::string_view no_cartridge = "No cartridge\nClean the contacts\nand try again.";
            constexpr bn::string_view cart_not_supported = "Can't write cart\nThis flash chip is\nnot supported.";
            constexpr bn::string_view
                start_by_multiboot = "Not possible here\nStart OpenFlash with\nthe ESP32, not from\na cartridge.";
            constexpr bn::string_view
                cart_erase_failed = "Erase failed\nThe chip did not\nerase. Clean contacts\nand try again.";
            constexpr bn::string_view
                cart_write_failed = "Write failed\nWrong data on chip.\nClean contacts and\ntry again.";
            constexpr bn::string_view
                cart_verify_failed = "Verify failed\nData changed on chip.\nClean contacts and\ntry again.";
            constexpr bn::string_view cart_locked = "Cart is locked\nTurn the GBA off and\non, then try again.";

            // Files and the ESP32
            constexpr bn::string_view no_rom_selected = "No ROM selected\nChoose a file first.";
            constexpr bn::string_view no_save_selected = "No save selected\nChoose a file first.";
            constexpr bn::string_view rom_read_failed = "Can't read file\nCheck the file and\nthe SD card.";
            constexpr bn::string_view sd_write_failed = "SD write failed\nThe SD card may be\nfull or damaged.";
            constexpr bn::string_view sd_not_ready = "SD card not ready\nInsert it, then\nrestart the ESP32.";
            constexpr bn::string_view no_answer = "No answer\nCheck the link cable\nand the ESP32.";
            constexpr bn::string_view update_esp32 = "Wrong version\nUpdate the ESP32 and\nstart the GBA again.";

            // Saves
            constexpr bn::string_view no_save = "No save found\nThis game does not\nsave, or in an\nunknown way.";
            constexpr bn::string_view save_chip_missing = "No save chip\nThe game needs one,\nbut it is missing.";
            constexpr bn::string_view
                patched_save = "Save not readable\nThe game was changed\nto save in another\nway.";
            constexpr bn::string_view wrong_save_size = "Wrong save file\nIts size does not fit\nto this game.";
            constexpr bn::string_view
                save_write_failed = "Save write failed\nClean the contacts\nand restore the save\nagain.";
            constexpr bn::string_view restore_not_supported = "Not supported\nSaves can only go to\nmulti-game carts.";

            // Space
            constexpr bn::string_view rom_too_big = "ROM is too big\nIt does not fit on\nthis cartridge.";

            // Multi-game cartridges, more of them are in cart_messages.h
            constexpr bn::string_view
                no_game_list = "No game list\nIf it had games, in\nthe main menu:\nPress L: Restore Cart";
            constexpr bn::string_view
                list_wrong = "List doesn't match\nThe game is not where\nthe list says. In the\nterminal: cart list";
            constexpr bn::string_view no_games = "No games\nThe game list of this\ncartridge is empty.";
            constexpr bn::string_view no_last_game = "No last game\nStart a game that\nsaves, and try again.";
            constexpr bn::string_view plan_refused = "Plan refused\nNothing was changed.\nUpdate both devices.";
            constexpr bn::string_view
                fram_failed = "Save memory error\nBack up the save of\nthe last game before\nyou play.";

            // Questions
            constexpr bn::string_view ask_without_save = "Flash anyway?\nThis game can't save\non this cartridge.";
            constexpr bn::string_view ask_without_ram = "Flash anyway?\nNo save memory found.\nThe game may not run.";

            constexpr bn::string_view ask_backup_layout = "Backup layout?\nThe game list and\nall saves.";
            constexpr bn::string_view ask_backup_cart = "Backup full cart?\nIt takes about\n20 minutes.";
            constexpr bn::string_view ask_restore_layout = "Restore layout?\nOnly the game list.\nSaves stay.";
            constexpr bn::string_view ask_restore_all = "Restore all?\nEverything that is\nin the backup file.";

            // At the end
            constexpr bn::string_view done_without_save = "Flash complete!\nThis game can't save.";
            constexpr bn::string_view done_save_buttons = "Flash complete!\nTo save, press\nL+R+SELECT+B.";
        }
    }
}

#endif // MESSAGES_H
