#include "bn_bg_tiles.h"
#include "bn_regular_bg_ptr.h"
#include "bn_regular_bg_item.h"
#include "bn_regular_bg_map_ptr.h"
#include "bn_regular_bg_tiles_items_tiles.h"

#include "main_menu_bg.h"
#include "flash_context.h"
#include "process_texts.h"
#include "scene_state_machine.h"

namespace openflash
{
    namespace gba
    {
        scene_state_machine::scene_state_machine()
        {
            _current_scene = nullptr;
        }

        scene_state_machine &scene_state_machine::instance()
        {
            static scene_state_machine instance;
            return instance;
        }

        void scene_state_machine::set_current_scene_state(scene_type type)
        {
            // Free the last scene
            if (_current_scene)
                _current_scene->exit();

            if (type == scene_type::MAIN_MENU)
                _current_scene = &_main_menu_bg_scene;
            else if (type == scene_type::FILE_BROWSER)
                _current_scene = &_file_brower_scene;
            else if (type == scene_type::FLASH_SCREEN)
                _current_scene = &_flash_screen_bg_scene;
            else if (type == scene_type::DUMP_ROM_INFO)
                _current_scene = &_dump_rom_info_scene;
            else if (type == scene_type::PROCESS_PROGRESS)
            {
                const auto process = flash_context::instance().get_requested_process_type();
                _current_scene = &_process_progress_scene;

                if (process.has_value())
                    _current_scene->set_title(process_texts::get_title(process.value()));
            }
            else if (type == scene_type::SAVE_PROCESS_SCREEN)
                _current_scene = &_process_save_info_scene;
            else if (type == scene_type::SAVE_PROCESS_SELECTION_SCREEN)
                _current_scene = &_save_process_selection_scene;
            else if (type == scene_type::CART_GAMES)
                _current_scene = &_cart_games_scene;
            else if (type == scene_type::CART_BACKUP)
                _current_scene = &_cart_backup_scene;
            else if (type == scene_type::CART_RESTORE)
                _current_scene = &_cart_restore_scene;
            // Add more scenes here, not exception handling for now

            _requested_scene.reset();

            _current_scene->enter();
        }

        void scene_state_machine::render_current_scene()
        {
            _current_scene->render();
        }

        void scene_state_machine::update_current_scene()
        {
            if (_current_scene)
                _current_scene->update();

            if (_requested_scene)
            {
                scene_type next_scene = *_requested_scene;
                set_current_scene_state(next_scene);
            }
        }

        void scene_state_machine::request_scene_state(scene_type type)
        {
            _requested_scene = type;
        }

        scene_type scene_state_machine::get_last_request_scene()
        {
            return _requested_scene.value();
        }
    }
}