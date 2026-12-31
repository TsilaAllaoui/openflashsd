#include "bn_keypad.h"
#include "bn_sprite_items_save.h"

#include "api/cart_api.h"
#include "flash_context.h"
#include "save_process_selection_scene.h"
#include "scene_state_machine.h"

namespace openflash
{
    namespace gba
    {
        namespace
        {
            constexpr choice_scene::layout screen = {"Save process",
                                                     bn::sprite_items::save,
                                                     "A: Choose  B: Back  SELECT: Refresh Cart",
                                                     {{"Backup save to SD Card", bn::sprite_items::save, false},
                                                      {"Restore from SD Card", bn::sprite_items::save, true}}};
        }

        save_process_selection_scene::save_process_selection_scene() :
            choice_scene(scene_type::SAVE_PROCESS_SELECTION_SCREEN, screen)
        {
        }

        void save_process_selection_scene::request_cart_infos()
        {
            _request_status = request_status::PENDING;
            api::cart_api::instance().request_cart_infos();
            _loading_pop_up.emplace("Getting cart infos...", false);
            _loading_pop_up->render();
        }

        void save_process_selection_scene::enter()
        {
            choice_scene::enter();
            request_cart_infos();
        }

        void save_process_selection_scene::exit()
        {
            _loading_pop_up.reset();
            _request_status = request_status::IDLE;
            choice_scene::exit();
        }

        void save_process_selection_scene::update()
        {
            if (_request_status == request_status::PENDING)
            {
                auto &cart_api = api::cart_api::instance();
                cart_api.update();

                if (!cart_api.response_available())
                    return;

                flash_context::instance().set_current_cart_infos(cart_api.get_cart_infos_response());
                _loading_pop_up.reset();
                _request_status = request_status::RECENTLY_CHANGED;
                return;
            }

            if (_request_status == request_status::RECENTLY_CHANGED)
            {
                _request_status = request_status::IDLE;
                return;
            }

            if (bn::keypad::select_pressed() && !is_asking())
            {
                request_cart_infos();
                return;
            }

            choice_scene::update();
        }

        bn::string_view save_process_selection_scene::get_question(int index) const
        {
            return index == 0 ? "Backup Save?" : "Restore Save?";
        }

        void save_process_selection_scene::choose(int index)
        {
            auto &context = flash_context::instance();

            if (index == 0)
            {
                context.set_requested_process_type(process_type::BACKUP_SAVE);
                scene_state_machine::instance().request_scene_state(scene_type::PROCESS_PROGRESS);
            }
            else
            {
                context.set_current_file_filter(file_type::SAVE_FILE);
                scene_state_machine::instance().request_scene_state(scene_type::FILE_BROWSER);
            }
        }
    }
}