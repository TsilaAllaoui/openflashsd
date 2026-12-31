#ifndef FLASH_CONTEXT_H
#define FLASH_CONTEXT_H

#include "constants.h"
#include "rom_infos.h"
#include "file_entry.h"
#include "cart_infos.h"
#include "save_infos.h"
#include "process_infos.h"
#include "cart_layout.h"
#include "bn_optional.h"
#include "bn_string.h"

namespace openflash
{
    namespace gba
    {
        // What was chosen in Cart Tools. The process asks its questions on the screen when this is set,
        // and in the terminal of the ESP32 when it is not.
        struct cart_choice
        {
            bn::string<max_file_path_character> backup_path; // To restore
            uint32_t game_key = 0;                           // To erase, see cart_layout::save_key()
            bn::string<cart_layout::title_size> game_title;
        };

        class flash_context
        {
        private:
            flash_context();

            bn::optional<rom_infos> _current_rom_infos;
            bn::optional<cart_infos> _current_cart_infos;
            bn::optional<file_type> _current_file_filter;
            bn::optional<save_infos> _current_save_infos;
            bn::optional<process_type> _current_process_type;
            bn::optional<cart_choice> _cart_choice;

        public:
            ~flash_context() = default;
            static flash_context &instance();
            void set_current_rom_infos(const rom_infos &infos);
            bn::optional<rom_infos> get_current_rom_infos();
            void set_current_cart_infos(const cart_infos &infos);
            bn::optional<cart_infos> get_current_cart_infos();
            void set_current_file_filter(const bn::optional<file_type> &type);
            bn::optional<file_type> get_current_file_filter();
            void set_current_save_infos(const save_infos &infos);
            bn::optional<save_infos> get_current_save_infos();
            void set_requested_process_type(const process_type &type);
            bn::optional<process_type> get_requested_process_type();
            void set_cart_choice(const bn::optional<cart_choice> &choice);
            const bn::optional<cart_choice> &get_cart_choice() const;
        };
    }
}

#endif // FLASH_CONTEXT_H