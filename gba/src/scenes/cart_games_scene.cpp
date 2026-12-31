#include "bn_algorithm.h"
#include "bn_bg_tiles.h"
#include "bn_keypad.h"
#include "bn_regular_bg_item.h"
#include "bn_regular_bg_map_ptr.h"
#include "bn_regular_bg_tiles_items_tiles.h"
#include "bn_sprite_items_cursor.h"
#include "bn_sprite_items_gbacart.h"

#include "cart_games_scene.h"
#include "common_variable_8x16_sprite_font.h"
#include "file_browser_bg.h"
#include "flash_context.h"
#include "messages.h"
#include "multi_cart.h"
#include "process_texts.h"
#include "scene_state_machine.h"
#include "utilities/string_helpers.h"
#include "utilities/text_helpers.h"

#ifdef USEMOCK
#include "mock/mocks.h"
#endif

namespace openflash
{
    namespace gba
    {
        namespace
        {
            constexpr int size_x = bn::display::width() / 3 + 25; // Right end of the texts

            bn::string<cart_layout::title_size> title_of(const cart_layout::game &entry)
            {
                bn::string<cart_layout::title_size> title;

                for (int i = 0; i < cart_layout::title_size && entry.title[i]; ++i)
                {
                    // The font only holds these characters.
                    const char character = entry.title[i];
                    title.push_back(character >= ' ' && character <= '~' ? character : '?');
                }

                return title;
            }
        }

        cart_games_scene::cart_games_scene() :
            _text_generator(common::variable_8x16_sprite_font)
        {
            _text_generator.set_bg_priority(1);
        }

        const cart_layout::config &cart_games_scene::get_list() const
        {
#ifdef USEMOCK
            return mock::mock_cart_list();
#else
            return multi_cart::get_list();
#endif
        }

        void cart_games_scene::enter()
        {
            bn::bg_tiles::set_allow_offset(false);
            _background = bn::regular_bg_item(bn::regular_bg_tiles_items::tiles,
                                              bn::regular_bg_tiles_items::tiles_palette,
                                              openflash::file_browser_bg_map_item)
                              .create_bg(0, 0);
            _background->set_top_left_position(0, 0);
            bn::regular_bg_map_ptr map = _background->map();
            map.reload_cells_ref();
            _background->set_priority(1);
            bn::bg_tiles::set_allow_offset(true);

            text_helpers::draw_centered(_text_generator, "Erase Game", screen_top + 12, _title_sprites);
            _sprites.push_back(bn::sprite_items::gbacart.create_sprite(screen_left + 12, screen_top + 12));
            _sprites.push_back(bn::sprite_items::cursor.create_sprite(screen_left + 12, file_y));

            for (auto &sprite : _sprites)
                sprite.set_bg_priority(1);

#ifdef USEMOCK
            bn::string_view problem;
#else
            bn::string_view problem = process_texts::get_list_problem(multi_cart::load());
#endif
            _count = problem.empty() ? get_list().count : 0;

            if (problem.empty() && _count == 0)
                problem = messages::no_games;

            if (!problem.empty())
            {
                _sprites.back().set_visible(false);
                _pop_up.emplace(problem, true, false);
                _pop_up->render();
                return;
            }

            _index = 0;
            show_page();
        }

        void cart_games_scene::exit()
        {
            _pop_up.reset();
            _sprites.clear();
            _icons.clear();
            _text_sprites.clear();
            _title_sprites.clear();
            _background.reset();
        }

        void cart_games_scene::show_page()
        {
            const auto &list = get_list();
            const int first = _index / max_file_count_pagination * max_file_count_pagination;
            const int end = bn::min(first + max_file_count_pagination, _count);

            _text_sprites.clear();
            _icons.clear();

            bn::string<32> range = bn::to_string<16>(first + 1);
            range += "-";
            range += bn::to_string<16>(end);
            range += "/";
            range += bn::to_string<16>(_count);

            text_helpers::draw_left(_text_generator,
                                    "A: Erase  B: Back",
                                    screen_left + 20,
                                    screen_top + 30,
                                    _text_sprites);
            bn::string<32> space = "Free: ";
            space += string_helpers::format_size(cart_layout::free_blocks(list) * cart_layout::block_size);

            text_helpers::draw_right(_text_generator, range, size_x, screen_top + 12, _text_sprites);
            text_helpers::draw_right(_text_generator, space, size_x, screen_top + 30, _text_sprites);

            for (int i = first; i < end; ++i)
            {
                const int y = file_y + (i - first) * text_spacing_y;
                _icons.push_back(bn::sprite_items::gbacart.create_sprite(file_x - 12, y));
                _icons.back().set_bg_priority(1);
                text_helpers::draw_left(_text_generator, title_of(list.games[i]), file_x, y, _text_sprites);
                text_helpers::draw_right(_text_generator,
                                         string_helpers::format_size(list.games[i].size),
                                         size_x,
                                         y,
                                         _text_sprites);
            }

            _sprites.back().set_y(file_y + (_index - first) * text_spacing_y);
        }

        void cart_games_scene::select(int index)
        {
            const int old_page = _index / max_file_count_pagination;
            _index = bn::clamp(index, 0, _count - 1);

            if (_index / max_file_count_pagination != old_page)
                show_page();
            else
                _sprites.back().set_y(file_y + _index % max_file_count_pagination * text_spacing_y);
        }

        void cart_games_scene::ask()
        {
            const auto &list = get_list();
            bn::string<max_message_size> question = "Erase Game?\n";
            question += title_of(list.games[_index]);

            if (list.saves.save_class[_index] != cart_layout::class_none)
                question += "\nThe save goes, too.\nA copy stays on SD.";

            _pop_up.emplace(question, true, true, &_sprites.back());
            _pop_up->render();
        }

        void cart_games_scene::erase()
        {
            const auto &entry = get_list().games[_index];
            cart_choice choice;
            choice.game_key = cart_layout::save_key(entry);
            choice.game_title = title_of(entry);

            auto &context = flash_context::instance();
            context.set_cart_choice(choice);
            context.set_requested_process_type(process_type::CART_ERASE);
            scene_state_machine::instance().request_scene_state(scene_type::PROCESS_PROGRESS);
        }

        void cart_games_scene::update()
        {
            if (_pop_up)
            {
                _pop_up->update();

                if (_pop_up->is_open())
                    return;

                const bool accepted = _pop_up->get_confirmation_response() == confirmation_request_status::POSITIVE;
                _pop_up.reset();

                if (accepted)
                    erase();
                else if (_count == 0)
                    scene_state_machine::instance().request_scene_state(scene_type::MAIN_MENU);

                return;
            }

            if (bn::keypad::b_pressed())
                scene_state_machine::instance().request_scene_state(scene_type::MAIN_MENU);
            else if (bn::keypad::a_pressed())
                ask();
            else if (bn::keypad::down_pressed())
                select(_index + 1);
            else if (bn::keypad::up_pressed())
                select(_index - 1);
            else if (bn::keypad::right_pressed())
                select(_index + max_file_count_pagination);
            else if (bn::keypad::left_pressed())
                select(_index - max_file_count_pagination);
        }

        void cart_games_scene::render()
        {
        }

        scene_type cart_games_scene::get_scene_type()
        {
            return scene_type::CART_GAMES;
        }

        void cart_games_scene::set_title(const bn::string_view &)
        {
        }
    }
}