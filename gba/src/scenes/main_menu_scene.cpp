#include "bn_keypad.h"
#include "bn_core.h"
#include "bn_display.h"
#include "bn_bg_tiles.h"
#include "bn_regular_bg_item.h"
#include "bn_regular_bg_map_ptr.h"
#include "bn_regular_bg_tiles_items_tiles.h"

#include "cart_api.h"
#include "pop_up_bg.h"
#include "file_entry.h"
#include "flash_chip.h"
#include "cart_tools_bg.h"
#include "main_menu_bg.h"
#include "flash_context.h"
#include "main_menu_scene.h"
#include "utilities/pop_up.h"
#include "scene_state_machine.h"
#include "utilities/text_helpers.h"
#include "utilities/color_helpers.h"
#include "common_variable_8x8_sprite_font.h"
#include "common_variable_8x16_sprite_font.h"

#ifndef USEMOCK
#include "communication/utilities.h"
#endif

namespace openflash
{
    namespace gba
    {
        namespace
        {
            // Both pages have three buttons at the same places. The space moves the first title.
            struct menu_page
            {
                bn::string_view title;
                const bn::regular_bg_map_item &map;
                bn::string_view buttons[3];
            };

            constexpr int button_count = 3;

            bool cart_tools_available()
            {
#ifdef USEMOCK
                return true;
#else
                return find_multi_game_chip();
#endif
            }

            const menu_page &get_page(bool cart_tools)
            {
                static const menu_page main_page = {"OpenFlashSD",
                                                    openflash::main_menu_bg_map_item,
                                                    {" Flash Cart", "Cart Dump", "Save Manager"}};
                static const menu_page cart_tools_page = {"Cart Tools",
                                                          openflash::cart_tools_bg_map_item,
                                                          {" Erase Game", "Backup Cart", "Restore Cart"}};
                return cart_tools ? cart_tools_page : main_page;
            }
        }

        main_menu_bg_scene::main_menu_bg_scene() :
            _type(scene_type::MAIN_MENU),
            _background(),
            _selector(),
            _text_generator_8x16(bn::sprite_text_generator(common::variable_8x16_sprite_font)),
            _text_generator_8x8(bn::sprite_text_generator(common::variable_8x8_sprite_font)),
            _current_menu_index(0),
            _pending_cart_infos_request(false),
            _popup()
        {
        }

        void main_menu_bg_scene::move_selector(int index)
        {
            _current_menu_index = index;
            _selector.update_position(index, get_page(_showing_cart_tools).buttons[index]);
        }

        // Enters this scene again, which also looks for the chip again.
        void main_menu_bg_scene::show_page(bool cart_tools)
        {
            _showing_cart_tools = cart_tools;
            _current_menu_index = 0;
            scene_state_machine::instance().request_scene_state(scene_type::MAIN_MENU);
        }

        void main_menu_bg_scene::enter()
        {
            _cart_tools_available = cart_tools_available();

            // The cartridge can be another one than before.
            if (_showing_cart_tools && !_cart_tools_available)
            {
                _showing_cart_tools = false;
                _current_menu_index = 0;
            }

            const auto &page = get_page(_showing_cart_tools);
            _text_generator_8x16.set_left_alignment();

            // header
            text_helpers::draw_centered(_text_generator_8x16, page.title, screen_top + 12, _text_sprites);

            // background
            bn::bg_tiles::set_allow_offset(false);
            _background.emplace(bn::regular_bg_item(bn::regular_bg_tiles_items::tiles,
                                                    bn::regular_bg_tiles_items::tiles_palette,
                                                    page.map)
                                    .create_bg(0, 0));
            _background.value().set_top_left_position(0, 0);
            bn::regular_bg_map_ptr bg_map_ptr = _background.value().map();
            bg_map_ptr.reload_cells_ref();
            bn::bg_tiles::set_allow_offset(true);

            text_helpers::draw_centered(_text_generator_8x8,
                                        _showing_cart_tools     ? "A: Choose  L/R: Menu  SELECT: Refresh"
                                        : _cart_tools_available ? "A: Choose  L/R: Tools  SELECT: Refresh"
                                                                : "A: Choose      SELECT: Refresh cart",
                                        65,
                                        _text_sprites);

            // selector
            _selector = selector();
            _selector.render();
            move_selector(_current_menu_index);
        }

        void main_menu_bg_scene::exit()
        {
            _selector.dismiss();
            _text_sprites.clear();
            _background.reset();
            if (_popup)
                _popup.reset();
        }

        void main_menu_bg_scene::update()
        {
            if (_pending_cart_infos_request)
            {
                api::cart_api::instance().update();
                _popup.emplace("Getting cart infos...", false);
                _popup->update();
                _popup->render();

                if (api::cart_api::instance().response_available())
                {
                    _popup->dismiss();
                    _pending_cart_infos_request = false;
                    auto current_cart_infos = api::cart_api::instance().get_cart_infos_response();
                    flash_context::instance().set_current_cart_infos(current_cart_infos);

                    if (cart_tools_available() != _cart_tools_available)
                        show_page(false);
                }

                return;
            }

            _selector.update();
            if (bn::keypad::right_pressed())
            {
                if (_current_menu_index < button_count - 1)
                    move_selector(_current_menu_index + 1);
            }
            if (bn::keypad::left_pressed())
            {
                if (_current_menu_index > 0)
                    move_selector(_current_menu_index - 1);
            }
            if (_cart_tools_available && (bn::keypad::l_pressed() || bn::keypad::r_pressed()))
                show_page(!_showing_cart_tools);
            else if (_showing_cart_tools && bn::keypad::b_pressed())
                show_page(false);
            else if (bn::keypad::a_pressed())
                choose();
            if (bn::keypad::select_pressed())
            {
                _pending_cart_infos_request = true;
                api::cart_api::instance().request_cart_infos();
            }

#ifndef USEMOCK
            // Last, so a job that was just delivered is not replaced by a button.
            check_terminal_job();
#endif
        }

        void main_menu_bg_scene::choose()
        {
            constexpr scene_type main_scenes[] = {scene_type::FILE_BROWSER,
                                                  scene_type::DUMP_ROM_INFO,
                                                  scene_type::SAVE_PROCESS_SELECTION_SCREEN};
            constexpr scene_type cart_tools_scenes[] = {scene_type::CART_GAMES,
                                                        scene_type::CART_BACKUP,
                                                        scene_type::CART_RESTORE};

            // For the file browser behind the first button.
            flash_context::instance().set_current_file_filter(file_type::GBA_FILE);
            scene_state_machine::instance().request_scene_state((_showing_cart_tools
                                                                     ? cart_tools_scenes
                                                                     : main_scenes)[_current_menu_index]);
        }

#ifndef USEMOCK
        // Commands for multi-game cartridges are typed into the terminal of the ESP32.
        void main_menu_bg_scene::check_terminal_job()
        {
            constexpr int request_interval_frames = 60;

            while (receive_packet(received_packet))
            {
                const auto &payload = received_packet.payload;

                if (received_packet.cmd != command::GET_JOB || received_packet.sequence_number != _job_sequence
                    || payload.size() != 2 || payload[0] != static_cast<uint8_t>(status::OK))
                    continue;

                const auto job = static_cast<cart_job>(payload[1]);

                if (job == cart_job::BACKUP)
                    flash_context::instance().set_requested_process_type(process_type::CART_BACKUP);
                else if (job == cart_job::FULL_BACKUP)
                    flash_context::instance().set_requested_process_type(process_type::CART_FULL_BACKUP);
                else if (job == cart_job::RESTORE)
                    flash_context::instance().set_requested_process_type(process_type::CART_RESTORE);
                else if (job == cart_job::FULL_RESTORE)
                    flash_context::instance().set_requested_process_type(process_type::CART_FULL_RESTORE);
                else if (job == cart_job::ERASE)
                    flash_context::instance().set_requested_process_type(process_type::CART_ERASE);
                else
                    continue;

                // The terminal knows what was chosen.
                flash_context::instance().set_cart_choice(bn::nullopt);
                scene_state_machine::instance().request_scene_state(scene_type::PROCESS_PROGRESS);
                return;
            }

            if (--_frames_until_job_request <= 0)
            {
                _frames_until_job_request = request_interval_frames;
                _job_sequence = sequence_number;
                send_packet(nullptr, 0, command::GET_JOB);
            }
        }
#endif

        void main_menu_bg_scene::render()
        {
            // _selector.render();
        }

        scene_type main_menu_bg_scene::get_scene_type()
        {
            return _type;
        }

        void main_menu_bg_scene::set_title(const bn::string_view &title)
        {
            _title = title;
        }
    }
}