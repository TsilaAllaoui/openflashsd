#include "bn_sprite_items_file.h"
#include "bn_sprite_items_gbacart.h"
#include "bn_sprite_items_sdcard.h"

#include "cart_choice_scene.h"
#include "flash_context.h"
#include "messages.h"
#include "scene_state_machine.h"

namespace openflash
{
    namespace gba
    {
        namespace
        {
            constexpr bn::string_view hint = "A: Choose  B: Back";

            constexpr choice_scene::layout backup_screen = {
                "Backup Cart",
                bn::sprite_items::gbacart,
                hint,
                {{"Layout: list and saves", bn::sprite_items::file, false},
                 {"Full cart: 20 minutes", bn::sprite_items::sdcard, false}}};

            constexpr choice_scene::layout restore_screen = {
                "Restore Cart",
                bn::sprite_items::gbacart,
                hint,
                {{"Layout: game list only", bn::sprite_items::file, true},
                 {"All data in the file", bn::sprite_items::sdcard, true}}};
        }

        cart_backup_scene::cart_backup_scene() :
            choice_scene(scene_type::CART_BACKUP, backup_screen)
        {
        }

        bn::string_view cart_backup_scene::get_question(int index) const
        {
            return index == 0 ? messages::ask_backup_layout : messages::ask_backup_cart;
        }

        void cart_backup_scene::choose(int index)
        {
            flash_context::instance().set_requested_process_type(index == 0 ? process_type::CART_BACKUP
                                                                            : process_type::CART_FULL_BACKUP);
            scene_state_machine::instance().request_scene_state(scene_type::PROCESS_PROGRESS);
        }

        cart_restore_scene::cart_restore_scene() :
            choice_scene(scene_type::CART_RESTORE, restore_screen)
        {
        }

        bn::string_view cart_restore_scene::get_question(int index) const
        {
            return index == 0 ? messages::ask_restore_layout : messages::ask_restore_all;
        }

        void cart_restore_scene::choose(int index)
        {
            auto &context = flash_context::instance();
            context.set_requested_process_type(index == 0 ? process_type::CART_RESTORE
                                                          : process_type::CART_FULL_RESTORE);
            context.set_current_file_filter(file_type::CART_BACKUP_FILE);
            scene_state_machine::instance().request_scene_state(scene_type::FILE_BROWSER);
        }
    }
}