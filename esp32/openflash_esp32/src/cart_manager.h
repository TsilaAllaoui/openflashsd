#ifndef CART_MANAGER_H
#define CART_MANAGER_H

#include <cstdint>
#include <string>
#include <vector>

#include "cart_backup.h"
#include "cart_layout.h"
#include "cart_list.h"
#include "common.h"
#include "drivers/i_filesystem.h"
#include "file_reader.h"
#include "game_fixes.h"
#include "save_patcher.h"

namespace openflash
{
    namespace esp32
    {
        // Everything the ESP32 does for multi-game cartridges: it keeps the backups, decides where a
        // new game goes and builds the new game list. The GBA only follows the plan, see PLAN_CART.
        // Nothing is planned without a checked backup of the current state of the cartridge.
        class cart_manager
        {
        public:
            struct part
            {
                cart_part_kind kind;
                uint32_t address;
                uint32_t size;
            };

            struct cart_plan
            {
                save_patch patch = save_patch::NO_SAVE;
                std::vector<part> parts; // In the order in which they must be done
            };

            // What was chosen on the screen of the GBA. Commands of the terminal do not have it.
            struct screen_choice
            {
                bool confirmed = false;

                // RESTORE
                bool everything = false;
                std::string backup_path;

                // ERASE
                uint32_t game_key = 0;
            };

        private:
            enum class step
            {
                IDLE,
                CHECK_CURRENT, // The backup that was just made
                CHECK_SOURCE,  // The backup to restore
                CHECK_GAME,
                PLACE_GAME,
                CHOOSE_GAME, // Waiting for a number in the terminal
                CONFIRM,     // Waiting for yes or no, in the terminal or on the screen
                READY,
                FAILED
            };

            enum class reply
            {
                NONE,
                YES,
                NO
            };

            i_filesystem &_filesystem;
            file_reader &_reader;
            save_patcher &_save_patcher;
            game_fixes _game_fixes;

            // Typed into the terminal, not started yet.
            cart_job _job = cart_job::NONE;
            std::string _requested_path;
            bool _requested_all = false;

            // The restore that was started.
            std::string _source_path;
            bool _restore_all = false;

            step _step = step::IDLE;
            cart_action _action = cart_action::INSTALL;
            reply _reply = reply::NONE;
            bool _on_screen = false; // The GBA asks the user, not the terminal
            std::string _question;   // For the screen
            int _chosen_game = -1;
            std::string _error;
            cart_plan _plan;

            std::string _current_path;
            cart_backup _current; // Made by the running process
            cart_backup _source;  // The one to restore

            std::string _game_path;
            uint32_t _game_size = 0;

            cart_list _list; // The list to write
            cart_layout::vault_record _new_vault = {};

            std::vector<std::string> backup_files();
            // Without a name the newest one. with_saves: only look for those with the saves of all games.
            std::string find_backup(const std::string &name, bool with_saves = false);
            void show_list(cart_backup &backup, const cart_layout::config &list);
            // Prints what is wrong with a game that the backup does not hold.
            void show_difference(cart_backup &backup, const cart_layout::game &entry);

            // The message is for the screen of the GBA, see max_message_size.
            void fail(const char *message);
            void ask(step question, const char *text);
            void start_plan(const screen_choice *choice);
            void choose_erase(const screen_choice *choice);
            void start_check(cart_backup &backup, const std::string &path, step next_step);
            bool check_part(cart_backup &backup); // True when the file is complete and undamaged
            bool read_current_list();
            void check_game();
            void place_game();
            void show_restore();
            void plan_restore();
            void show_erase();
            void plan_erase();
            void add_part(cart_part_kind kind, uint32_t address, uint32_t size);
            bool read_new_content(uint32_t address, uint8_t *data, uint32_t size);

        public:
            cart_manager(i_filesystem &filesystem, file_reader &reader, save_patcher &patcher);

            // Requests of the GBA, see GET_JOB, OPEN_CART, CLOSE_CART and PLAN_CART.
            cart_job take_job();
            bool open_cart(uint32_t key, uint32_t generation, uint8_t *bytes);
            void close_cart();
            status plan(cart_action action,
                        const std::string &game_path,
                        uint32_t game_size,
                        const screen_choice *choice = nullptr);
            plan_state get_plan_state() const; // While plan() is not finished
            // The question for the screen, empty when there is none or the terminal asks.
            const std::string &get_question() const;
            const cart_plan &get_plan() const;
            const std::string &get_error() const;

            // Path for the next backup, empty when there is none left.
            std::string new_backup_path();
            void backup_finished(const std::string &path);

            // While a plan is ready, the GBA reads the new content of the cartridge by address.
            bool ready() const;
            bool read(uint32_t address, uint8_t *data, uint32_t size);
            void forget_plan();

            // Commands of the terminal. An empty name means the newest backup with a usable list.
            void warn_if_open();
            void request_backup(bool full);
            void request_restore(bool all, const std::string &name);
            void request_erase();
            void answer(bool yes);
            void choose_game(int number);
            void show_files();
            void show_games(const std::string &name);
        };
    }
}

#endif // CART_MANAGER_H
