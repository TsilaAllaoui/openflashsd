#include "bn_bg_tiles.h"
#include "bn_keypad.h"
#include "bn_regular_bg_item.h"
#include "bn_regular_bg_map_ptr.h"
#include "bn_regular_bg_tiles_items_tiles.h"
#include "bn_sprite_items_arrow.h"
#include "bn_sprite_items_gbacart.h"

#include "big_selector_bg.h"
#include "choice_scene.h"
#include "color_helpers.h"
#include "common_variable_8x16_sprite_font.h"
#include "common_variable_8x8_sprite_font.h"
#include "save_process_selection_scene_bg.h"
#include "scene_state_machine.h"
#include "utilities/text_helpers.h"

namespace openflash
{
    namespace gba
    {
        namespace
        {
            // The boxes in the background.
            constexpr int button_y[] = {screen_top + 60, screen_top + 110};
            constexpr int selector_y[] = {48, 96};
            constexpr int button_text_x = 25;

            // The boxes have the light colour of the other screens. White text needs a darker one, so it
            // is replaced while this screen is open.
            constexpr bn::color light_color(24, 30, 30);
            constexpr bn::color button_color(9, 19, 21);

            bn::regular_bg_ptr create_background(const bn::regular_bg_map_item &map, int priority)
            {
                bn::bg_tiles::set_allow_offset(false);
                auto background = bn::regular_bg_item(bn::regular_bg_tiles_items::tiles,
                                                      bn::regular_bg_tiles_items::tiles_palette,
                                                      map)
                                      .create_bg(0, 0);
                background.set_top_left_position(0, 0);
                bn::regular_bg_map_ptr map_ptr = background.map();
                map_ptr.reload_cells_ref();
                background.set_priority(priority);
                bn::bg_tiles::set_allow_offset(true);
                return background;
            }
        }

        choice_scene::choice_scene(scene_type type, const layout &screen) :
            _layout(screen),
            _type(type),
            _text_generator_8x16(common::variable_8x16_sprite_font),
            _text_generator_8x8(common::variable_8x8_sprite_font)
        {
        }

        bool choice_scene::is_asking() const
        {
            return _pop_up.has_value();
        }

        void choice_scene::add_button(const button &item, int y)
        {
            _sprites.push_back(bn::sprite_items::gbacart.create_sprite(screen_left + 40, y));
            _sprites.push_back(bn::sprite_items::arrow.create_sprite(screen_left + 56, y));
            _sprites.back().set_horizontal_flip(item.to_cart);
            _sprites.push_back(item.storage.create_sprite(screen_left + 72, y));

            text_helpers::draw_centered_at(_text_generator_8x8, item.text, button_text_x, y, _text_sprites);
        }

        void choice_scene::move_selector(int index)
        {
            _index = index;
            _big_selector_bg->set_y(selector_y[index]);
        }

        void choice_scene::enter()
        {
            _background = create_background(openflash::save_process_selection_scene_bg_map_item, 1);
            _big_selector_bg = create_background(openflash::big_selector_bg_map_item, 0);
            color_helpers::replace_bg_color(*_background, light_color, button_color);
            move_selector(0);

            text_helpers::draw_centered(_text_generator_8x16, _layout.title, screen_top + 12, _text_sprites);
            text_helpers::draw_centered(_text_generator_8x8, _layout.hint, 65, _text_sprites);
            _sprites.push_back(_layout.icon.create_sprite(screen_left + 12, screen_top + 12));

            for (int i = 0; i < 2; ++i)
                add_button(_layout.buttons[i], button_y[i]);

            for (auto &sprite : _sprites)
                sprite.set_bg_priority(1);

            for (auto &sprite : _text_sprites)
                sprite.set_bg_priority(1);
        }

        void choice_scene::exit()
        {
            _pop_up.reset();
            _sprites.clear();
            _text_sprites.clear();
            color_helpers::replace_bg_color(*_background, button_color, light_color);
            _background.reset();
            _big_selector_bg.reset();
        }

        void choice_scene::update()
        {
            if (_pop_up)
            {
                _pop_up->update();

                if (_pop_up->is_open())
                    return;

                const bool accepted = _pop_up->get_confirmation_response() == confirmation_request_status::POSITIVE;
                _pop_up.reset();

                if (accepted)
                    choose(_index);
                else
                    _big_selector_bg->set_priority(0);

                return;
            }

            if (bn::keypad::b_pressed())
                scene_state_machine::instance().request_scene_state(scene_type::MAIN_MENU);
            else if (bn::keypad::a_pressed())
            {
                _big_selector_bg->set_priority(1);
                _pop_up.emplace(get_question(_index), true, true);
                _pop_up->render();
            }
            else if (bn::keypad::up_pressed())
                move_selector(0);
            else if (bn::keypad::down_pressed())
                move_selector(1);
        }

        void choice_scene::render()
        {
            if (_pop_up)
                return;

            static bn::color first_color(0, 17, 17);
            static bn::color second_color(0, 25, 25);
            static int frames = 0;
            static bool change = false;

            frames++;

            if (frames >= 25)
            {
                frames = 0;

                if (!change)
                    color_helpers::replace_bg_color(*_big_selector_bg, first_color, second_color);
                else
                    color_helpers::replace_bg_color(*_big_selector_bg, second_color, first_color);

                change = !change;
            }
        }

        scene_type choice_scene::get_scene_type()
        {
            return _type;
        }

        void choice_scene::set_title(const bn::string_view &)
        {
        }
    }
}