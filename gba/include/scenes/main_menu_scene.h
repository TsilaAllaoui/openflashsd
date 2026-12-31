#ifndef MAIN_MENU_SCENE_H
#define MAIN_MENU_SCENE_H

#include "bn_sprite_ptr.h"
#include "bn_regular_bg_ptr.h"
#include "bn_sprite_text_generator.h"

#include "scenes/i_scene.h"
#include "utilities/pop_up.h"
#include "scenes/scene_type.h"
#include "utilities/selector.h"

namespace openflash
{
    namespace gba
    {
        class main_menu_bg_scene : public i_scene
        {
        private:
            bn::string_view _title;
            scene_type _type;
            bn::optional<bn::regular_bg_ptr> _background;
            selector _selector;
            bn::sprite_text_generator _text_generator_8x16;
            bn::sprite_text_generator _text_generator_8x8;
            bn::vector<bn::sprite_ptr, 32> _text_sprites;
            int _current_menu_index;
            bool _cart_tools_available = false; // Only for multi-game cartridges
            bool _showing_cart_tools = false;
            bool _pending_cart_infos_request;
            bn::optional<pop_up> _popup;

            void move_selector(int index);
            void show_page(bool cart_tools);
            void choose();

#ifndef USEMOCK
            int _frames_until_job_request = 0;
            uint8_t _job_sequence = 0;

            void check_terminal_job();
#endif

        public:
            main_menu_bg_scene();
            virtual ~main_menu_bg_scene() = default;
            virtual void enter();
            virtual void exit();
            virtual void update();
            virtual void render();
            virtual scene_type get_scene_type();
            virtual void set_title(const bn::string_view &title);
        };
    }
}

#endif // MAIN_MENU_SCENE_H