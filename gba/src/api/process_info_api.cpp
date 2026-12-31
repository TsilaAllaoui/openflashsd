#include "process_info_api.h"
#include "bn_assert.h"

#ifdef USEMOCK
#include "bn_random.h"
#else
#include "bn_common.h"
#include "bn_timers.h"

#include "cart_api.h"
#include "cart_content.h"
#include "cart_messages.h"
#include "cart_reader.h"
#include "communication/fast_port.h"
#include "communication/utilities.h"
#include "fast_link.h"
#include "flash_chip.h"
#include "flash_context.h"
#include "messages.h"
#include "multi_cart.h"
#include "process_texts.h"

#include <cstring>
#endif

namespace openflash
{
    namespace gba
    {
        namespace api
        {
            namespace
            {
#ifdef USEMOCK
                bn::random process_random;
#else
                // A multiple of 8 for EEPROM. With its 4-byte offset it stays below 1024 bytes,
                // the smallest max_payload_size used by the example openflash.cfg files.
                constexpr int data_size = 1016;
                constexpr int offset_size = 4;

                // The SD card can pause for a moment while it erases, so wait up to 3 seconds.
                constexpr int reply_timeout_frames = 180;
                constexpr int max_attempts = 5;

                // Each damaged fast block adds its cost and each good one takes 1 away. The next clock
                // speed comes after three in a row, or when about one in five is damaged.
                constexpr int fast_failure_cost = 4;
                constexpr int max_fast_failures = 3 * fast_failure_cost;

                // Erasing a block takes about a second, but allow a worn chip much more.
                constexpr int erase_timeout_ticks = 30 * bn::timers::ticks_per_second();

                // The first erase is normal, the others repeat a block that was not written correctly.
                constexpr int max_block_erases = 4;

                // How long an update may wait for a reply. The next frame could come much later.
                constexpr int reply_wait_ticks = bn::timers::ticks_per_second() / 50;

                // Work this long before the screen is updated again. Waiting for the screen after every
                // block would cost up to a frame each time.
                constexpr int update_ticks = bn::timers::ticks_per_second() * 15 / 100;

                // Games without an automatic save write it when these buttons are pressed: L+R+SELECT+B,
                // the same ones as GBABR. KEYINPUT has a 0 for each pressed button.
                constexpr uint16_t save_buttons = 0x00F9;

                // Part of the progress bar for the backup before a multi-game cartridge is changed. When
                // only the game list changes, the backup takes most of the time.
                constexpr int safety_backup_progress(process_type type)
                {
                    return type == process_type::CART_ERASE || type == process_type::CART_RESTORE ? 70 : 15;
                }

                alignas(4) BN_DATA_EWRAM_BSS uint8_t request_payload[offset_size + data_size];

                // Save data on its way to the ESP32, or ROM data on its way to the flash chip. The rest
                // of the GBA's memory is needed for the program itself.
                constexpr uint32_t data_buffer_size = 3 * fast_block_size;
                alignas(4) BN_DATA_EWRAM_BSS uint8_t data_buffer[data_buffer_size];


                // Butano only sees buttons that are down during a screen update.
                bool cancel_button_down()
                {
                    return !(*reinterpret_cast<const volatile uint16_t *>(0x04000130) & 2);
                }

                void append_hex(bn::string<128> &text, uint32_t value, int digits)
                {
                    while (digits-- > 0)
                        text.push_back("0123456789ABCDEF"[(value >> (digits * 4)) & 15]);
                }

                process_status get_plan_status(openflash::plan_state state)
                {
                    switch (state)
                    {
                        case openflash::plan_state::CHECKING_GAME:
                            return process_status::CHECKING_GAME;

                        case openflash::plan_state::WAITING_FOR_ANSWER:
                            return process_status::SEE_TERMINAL;

                        default:
                            return process_status::CHECKING_BACKUP;
                    }
                }

                // What comes next in a backup file, see multi_cart::read_backup().
                process_status get_backup_status(process_type type, uint32_t offset)
                {
                    if (offset < cart_layout::fram_offset)
                        return process_status::READING_MENU;

                    const bool all_blocks = type == process_type::CART_FULL_BACKUP;
                    return all_blocks && offset >= cart_layout::blocks_offset ? process_status::READING_CART
                                                                              : process_status::READING_SAVES;
                }

                // Before a change, only what this change can destroy is copied. That is quick for most.
                multi_cart::backup_content get_backup_content(process_type type, bool game_is_known)
                {
                    switch (type)
                    {
                        case process_type::CART_FULL_BACKUP:
                            return multi_cart::backup_content::CHIP;

                        case process_type::CART_BACKUP:
                        case process_type::CART_FULL_RESTORE:
                            return multi_cart::backup_content::SAVES;

                        case process_type::CART_ERASE:
                            return game_is_known ? multi_cart::backup_content::LIST
                                                 : multi_cart::backup_content::SAVES;

                        default:
                            return multi_cart::backup_content::LIST;
                    }
                }

                bool is_cart_backup(process_type type)
                {
                    return type == process_type::CART_BACKUP || type == process_type::CART_FULL_BACKUP;
                }

                // Shown in the ESP32 log after "GBA DEBUG:", with the first line of the message.
                void log_flash_error(const flash_chip &chip, const bn::string_view &message, int erases_left)
                {
                    const auto &error = chip.get_last_error();
                    bn::string<128> text;

                    for (int i = 0; i < message.size() && message[i] != '\n'; ++i)
                        text.push_back(message[i]);

                    text += ": offset ";
                    append_hex(text, error.offset, 7);
                    text += ", status ";
                    append_hex(text, error.status, 4);
                    text += ", wanted ";
                    append_hex(text, error.wanted, 4);
                    text += ", got ";
                    append_hex(text, error.actual, 4);
                    text += ", erases left ";
                    append_hex(text, static_cast<uint32_t>(erases_left), 1);
                    gba::send_packet(reinterpret_cast<const uint8_t *>(text.data()),
                                     static_cast<uint16_t>(text.size()),
                                     openflash::command::DEBUG);
                }

                // Titles can contain characters that are not allowed in file names.
                void append_file_name(bn::string<max_file_path_character> &path, const bn::string_view &text)
                {
                    for (char character : text)
                    {
                        const bool allowed = (character >= '0' && character <= '9')
                                             || (character >= 'A' && character <= 'Z')
                                             || (character >= 'a' && character <= 'z') || character == ' '
                                             || character == '-';

                        path.push_back(allowed ? character : '_');
                    }
                }
#endif
            }

            process_info_api::process_info_api() :
                _current_process_infos(),
                _loading(false),
                _response_ready(false)
#ifdef USEMOCK
                ,
                _mock_frames(0)
#endif
            {
            }

            process_info_api &process_info_api::instance()
            {
                static process_info_api api;
                return api;
            }

            void process_info_api::start_process(process_type type)
            {
                _current_process_infos.emplace();
                _current_process_infos->progress = 0;
                _current_process_infos->speed = 0;
                _current_process_infos->elapsed_time = {0, 0};
                _current_process_infos->type = type;
                _current_process_infos->status = process_status::CHECKING_CART;
                _file_path.clear();
                _error = bn::string_view();
                _question = bn::string_view();
                _result = bn::string_view();
                _loading = false;
                _response_ready = false;
#ifdef USEMOCK
                _mock_frames = 0;
#else
                _step = step::IDLE;
                _offset = 0;
                _clock_index = fast_link_available ? 0 : fast_clock_count;
                _fast_failures = 0;
                _elapsed_seconds = 0;
                _changed = true;

                _buffer_start = 0;
                _buffer_end = 0;
                _save = save_layout();
                _patch_saves = true;
                _checking_save = false;
                _write_start = 0;
                _erases_left = max_block_erases;
                _erasing = false;
                _multi_cart = false;
                _writing_save = false;
                _check_list = false;
                _file_start = 0;
                _confirming_plan = false;
                // This question comes before the start, the one about a restore after its checks.
                _plan_confirmed = type == process_type::CART_ERASE;
                set_progress_range(0, 100, 0);
                _timer.restart();

                if (type != process_type::FLASHING && start_multi_cart(type))
                    return;

                if (type == process_type::DUMPING || type == process_type::BACKUP_SAVE)
                    start_backup(type);
                else if (type == process_type::FLASHING)
                    start_flashing();
                else
                    fail(messages::restore_not_supported);
#endif
            }

#ifndef USEMOCK
            void process_info_api::set_status(process_status status)
            {
                if (_current_process_infos->status == status)
                    return;

                _current_process_infos->status = status;
                _changed = true;
            }

            void process_info_api::start_backup(process_type type)
            {
                const auto cart = flash_context::instance().get_current_cart_infos();

                if (!cart.has_value() || !cart->cart_rom_infos.header_valid || cart->rom_size == 0)
                {
                    fail(messages::no_cartridge);
                    return;
                }

                const bool dumping = type == process_type::DUMPING;
                _save_type = cart->cart_rom_infos.savetype;
                _size = dumping ? cart->rom_size : cart_reader::save_size(_save_type);

                if (_size == 0)
                {
                    fail(messages::no_save);
                    return;
                }

                if (!dumping && (_save_type == save_type::FLASH_64K || _save_type == save_type::FLASH_128K))
                {
                    const auto chip = cart_reader::find_flash_chip();

                    if (chip == cart_reader::save_chip::MISSING)
                    {
                        fail(messages::save_chip_missing);
                        return;
                    }

                    // Only the first half would be readable, and half a save is worse than none.
                    if (chip == cart_reader::save_chip::SRAM && _save_type == save_type::FLASH_128K)
                    {
                        fail(messages::patched_save);
                        return;
                    }

                    // A patched 64 KiB game: read it as plain memory, which FLASH_64K already does.
                }

                _file_path = dumping ? "/dump/roms/" : "/dump/saves/";
                append_file_name(_file_path, cart->cart_rom_infos.name);
                _file_path += "_";
                append_file_name(_file_path, cart->cart_rom_infos.game_code);
                _file_path += dumping ? ".gba" : ".sav";

                set_status(dumping ? process_status::READING_CART : process_status::READING_SAVE);
                go_to(step::BEGIN);
            }

            void process_info_api::start_flashing()
            {
                const auto rom = flash_context::instance().get_current_rom_infos();

                if (!rom.has_value())
                {
                    fail(messages::no_rom_selected);
                    return;
                }

                if (running_from_cartridge())
                {
                    fail(messages::start_by_multiboot);
                    return;
                }

                _chip = find_flash_chip();

                if (!_chip)
                {
                    fail(messages::cart_not_supported);
                    return;
                }

                // What is known about this cartridge is about to become wrong.
                cart_api::instance().forget_cart();

                if (_chip->multi_game())
                {
                    start_multi_cart(process_type::FLASHING);
                    return;
                }

                _file_path = rom->file_path;
                set_status(process_status::CHECKING_GAME);
                go_to(step::OPEN);
            }

            // False when the cartridge holds just one game. Those need no session.
            bool process_info_api::start_multi_cart(process_type type)
            {
                const auto state = multi_cart::load();
                const bool one_game = type == process_type::DUMPING || type == process_type::BACKUP_SAVE
                                      || type == process_type::RESTORE_SAVE;
                const bool changes_list = type == process_type::FLASHING || type == process_type::CART_ERASE;

                if (state == multi_cart::state::NOT_FOUND && one_game)
                    return false;

                // Backing up and restoring the cartridge must also work when the list is damaged.
                if (one_game || changes_list)
                {
                    const auto problem = process_texts::get_list_problem(state);

                    if (!problem.empty())
                        fail(problem);
                    else if (one_game && !multi_cart::get_active_game())
                        fail(messages::no_last_game);

                    if (!_error.empty())
                        return true;
                }

                if (running_from_cartridge())
                {
                    fail(messages::start_by_multiboot);
                    return true;
                }

                _chip = find_flash_chip();

                if (!_chip || !multi_cart::use(*_chip))
                {
                    fail(messages::cart_not_supported);
                    return true;
                }

                if (type == process_type::FLASHING && !new_game_fits())
                    return true;

                _multi_cart = true;
                go_to(step::OPEN_CART);
                return true;
            }

            // Finds the usual reasons at once. The ESP32 checks the whole file later, after the backup.
            bool process_info_api::new_game_fits()
            {
                const auto rom = flash_context::instance().get_current_rom_infos();
                const auto &list = multi_cart::get_list();

                if (rom->file_size > cart_layout::bank_size)
                {
                    fail(cart_messages::rom_too_big);
                    return false;
                }

                // Homebrew games often have no code.
                for (int i = 0; i < list.count && rom->game_code.size() == 4; ++i)
                {
                    if (std::memcmp(&list.games[i].code, rom->game_code.data(), 4) == 0)
                    {
                        fail(cart_messages::already_on_cart);
                        return false;
                    }
                }

                if (list.count >= cart_layout::max_games)
                {
                    fail(cart_messages::list_full);
                    return false;
                }

                const int blocks = cart_layout::blocks_for(rom->file_size);
                const int largest = cart_layout::largest_free_place(list);

                if (blocks > largest)
                {
                    char text[openflash::max_message_size + 1];
                    cart_messages::write_cart_full(text, blocks, largest);
                    _message = text;
                    fail(_message);
                    return false;
                }

                return true;
            }

            openflash::cart_action process_info_api::get_cart_action() const
            {
                switch (_current_process_infos->type)
                {
                    case process_type::FLASHING:
                        return openflash::cart_action::INSTALL;

                    case process_type::CART_ERASE:
                        return openflash::cart_action::ERASE;

                    default:
                        return openflash::cart_action::RESTORE;
                }
            }

            // The save_key of the game to erase, 0 when the terminal asks for it later.
            uint32_t process_info_api::get_chosen_game() const
            {
                const auto &choice = flash_context::instance().get_cart_choice();
                return choice && _current_process_infos->type == process_type::CART_ERASE ? choice->game_key : 0;
            }

            // The ESP32 knows the right bytes, also when the last process was interrupted.
            void process_info_api::start_cart_session()
            {
                const auto &payload = gba::received_packet.payload;
                const auto type = _current_process_infos->type;
                const bool whole_chip = type != process_type::BACKUP_SAVE && type != process_type::RESTORE_SAVE;

                if (payload.size() != 5)
                    fail(messages::update_esp32);
                else if (!multi_cart::start(payload.data() + 1, whole_chip))
                    fail(messages::cart_locked);
                else
                    begin_cart_process();
            }

            void process_info_api::begin_cart_process()
            {
                const auto type = _current_process_infos->type;
                const bool dumping = type == process_type::DUMPING;

                if (dumping || type == process_type::BACKUP_SAVE || type == process_type::RESTORE_SAVE)
                {
                    const auto &game = *multi_cart::get_active_game();
                    char code[4];

                    for (int i = 0; i < 4; ++i)
                        code[i] = static_cast<char>(game.code >> (i * 8));

                    if (dumping)
                    {
                        const uint32_t start = _chip->map(game.first_block * cart_layout::block_size);
                        uint8_t header_code[4];
                        cart_reader::read_rom(start + 0xAC, header_code, 4);

                        for (int i = 0; i < 4; ++i)
                        {
                            if (header_code[i] != static_cast<uint8_t>(code[i]))
                            {
                                fail(messages::list_wrong);
                                return;
                            }
                        }
                    }

                    _size = dumping ? game.size : cart_layout::save_size(multi_cart::get_active_class());
                    _file_path = dumping ? "/dump/roms/" : "/dump/saves/";

                    for (int i = 0; i < cart_layout::title_size && game.title[i]; ++i)
                        append_file_name(_file_path, bn::string_view(&game.title[i], 1));

                    _file_path += "_";
                    append_file_name(_file_path, bn::string_view(code, 4));
                    _file_path += dumping ? ".gba" : ".sav";
                }
                else
                {
                    const uint32_t game = get_chosen_game();
                    _size = multi_cart::prepare_backup(get_backup_content(type, game != 0), game);
                    _file_path = cart_layout::backup_path;
                }

                // Everything that changes the cartridge starts with a backup.
                const bool only_backup = only_reads_cart(type);
                set_status(!only_backup                        ? process_status::SAFETY_BACKUP
                           : type == process_type::BACKUP_SAVE ? process_status::READING_SAVE
                           : is_cart_backup(type)              ? process_status::READING_MENU
                                                               : process_status::READING_CART);
                set_progress_range(0, only_backup ? 100 : safety_backup_progress(type), _size);
                go_to(step::BEGIN);
            }

            // Next bytes for the file on the SD card.
            void process_info_api::read_content(uint32_t offset, uint8_t *data, int size)
            {
                const auto type = _current_process_infos->type;

                if (type == process_type::DUMPING)
                {
                    if (_multi_cart)
                        offset = _chip->map(multi_cart::get_active_game()->first_block * cart_layout::block_size
                                            + offset);

                    cart_reader::read_rom(offset, data, size);
                }
                else if (!_multi_cart)
                    cart_reader::read_save(_save_type, offset, data, size);
                else if (type == process_type::BACKUP_SAVE || type == process_type::RESTORE_SAVE)
                    multi_cart::read_save(offset, data, size);
                else
                    multi_cart::read_backup(offset, data, size);
            }

            void process_info_api::backup_complete()
            {
                const auto type = _current_process_infos->type;

                _changed = true;

                if (type == process_type::RESTORE_SAVE)
                {
                    const auto save = flash_context::instance().get_current_save_infos();

                    if (!save.has_value())
                    {
                        fail(messages::no_save_selected);
                        return;
                    }

                    _file_path = save->file.path;
                    set_status(process_status::WRITING_SAVE);
                    go_to(step::OPEN);
                }
                else if (type == process_type::FLASHING)
                {
                    _file_path = flash_context::instance().get_current_rom_infos()->file_path;
                    set_status(process_status::CHECKING_BACKUP);
                    go_to(step::OPEN);
                }
                else if (only_reads_cart(type))
                    finish_cart_session();
                else
                {
                    const auto &choice = flash_context::instance().get_cart_choice();

                    if (choice && type != process_type::CART_ERASE)
                        _file_path = choice->backup_path;

                    set_status(process_status::CHECKING_BACKUP);
                    go_to(step::PLAN);
                }
            }

            void process_info_api::read_cart_plan()
            {
                const auto &payload = gba::received_packet.payload;

                if (!_plan.read(payload.data(), payload.size()))
                {
                    fail(messages::update_esp32);
                    return;
                }

                if (!_plan.is_safe(get_cart_action(), get_chosen_game()))
                {
                    fail(messages::plan_refused);
                    return;
                }

                _part = 0;
                _save = save_layout();
                _check_list = _plan.changes_list();
                set_progress_range(safety_backup_progress(_current_process_infos->type), 100, _plan.total_size());

                if (_plan.patch() == openflash::save_patch::UNSUPPORTED)
                {
                    _result = messages::done_without_save;
                    ask(messages::ask_without_save);
                }
                else
                    start_writing();
            }

            void process_info_api::next_part()
            {
                if (_part == _plan.count())
                {
                    finish_cart_session();
                    return;
                }

                const auto &part = _plan.part(_part++);
                const uint32_t end = part.address + part.size;

                if (part.kind == openflash::cart_part_kind::ERASE)
                {
                    set_status(process_status::ERASING_SAVE);
                    erase_range(part.address, end);
                }
                else if (part.address == cart_layout::fram_address)
                {
                    // An erased game leaves an empty save memory.
                    const bool erasing = _current_process_infos->type == process_type::CART_ERASE;
                    set_status(erasing ? process_status::ERASING_SAVE : process_status::WRITING_SAVE);
                    write_save_range(part.size);
                }
                else
                {
                    if (part.address == 0 && part.size <= cart_layout::block_size)
                        _part_status = process_status::WRITING_MENU;
                    else if (part.size == sizeof(cart_layout::vault_record))
                        _part_status = process_status::WRITING_SAVE;
                    else
                        _part_status = process_status::WRITING_CART;

                    write_range(part.address, end);
                }
            }

            void process_info_api::write_save_range(uint32_t size)
            {
                _writing_save = true;
                _offset = cart_layout::fram_address;
                _size = _offset + size;
                _part_start = _offset;
                _buffer_start = _offset;
                _buffer_end = _offset;

                // The mapper uses some bytes of the FRAM until the session ends.
                finish_cart_session();
            }

            void process_info_api::write_save_data()
            {
                if (!multi_cart::write_save(_offset - cart_layout::fram_address,
                                            data_buffer,
                                            static_cast<int>(_buffer_end - _offset)))
                {
                    fail(messages::save_write_failed);
                    return;
                }

                _offset = _buffer_end;
                _buffer_start = _buffer_end;
                update_progress();

                if (_offset < _size)
                {
                    go_to(step::READ);
                    return;
                }

                _writing_save = false;
                finish_range();
            }

            // Everything up to _size is done.
            void process_info_api::finish_range()
            {
                _done += _size - _part_start;
                _offset = _size;
                _part_start = _size;

                if (!_multi_cart)
                    complete();
                else if (_current_process_infos->type == process_type::RESTORE_SAVE)
                    finish_cart_session();
                else
                    next_part();
            }

            void process_info_api::finish_cart_session()
            {
                if (!_writing_save)
                    set_status(process_status::FINISHING);

                if (!multi_cart::started())
                {
                    if (_writing_save)
                        go_to(step::READ);
                    else
                        complete();
                }
                else if (multi_cart::finish())
                    go_to(step::CLOSE_CART);
                else
                    fail(messages::fram_failed);
            }

            void process_info_api::complete()
            {
                _step = step::IDLE;
                _current_process_infos->progress = 100;
                _changed = true;
            }

            void process_info_api::set_progress_range(int start, int end, uint32_t total)
            {
                _progress_start = start;
                _progress_end = end;
                _total = total;
                _done = 0;
                _already_blank = 0;
                _part_start = _offset;
                _write_start = _timer.elapsed_ticks();
            }

            uint32_t process_info_api::moved() const
            {
                return _done + (_offset - _part_start);
            }
#endif

            void process_info_api::request_process_infos()
            {
                if (!_current_process_infos.has_value())
                    BN_ERROR("Process is not started");

                _loading = true;
                _response_ready = false;
#ifdef USEMOCK
                _mock_frames = 15;
#endif
            }

#ifndef USEMOCK
            bool process_info_api::fast() const
            {
                return _clock_index < fast_clock_count;
            }

            void process_info_api::fast_block_arrived()
            {
                if (_fast_failures > 0)
                    --_fast_failures;
            }

            void process_info_api::fast_block_failed()
            {
                _fast_failures += fast_failure_cost;

                if (_fast_failures < max_fast_failures)
                    return;

                _fast_failures = 0;
                ++_clock_index;
            }

            void process_info_api::go_to(step next_step)
            {
                _step = next_step;
                _attempts_left = max_attempts;
                send_request();
            }

            // Fills request_payload. Returns the size of the request.
            int process_info_api::prepare_request(openflash::command &command, const uint8_t *&fast_data)
            {
                switch (_step)
                {
                    case step::BEGIN:
                        command = openflash::command::BEGIN_FILE;
                        _total = _size;
                        append_u32(request_payload, _size);
                        append_string(request_payload + 4, _file_path);
                        return 4 + 2 + _file_path.size();

                    case step::WRITE:
                        return prepare_write(command, fast_data);

                    case step::OPEN:
                        command = openflash::command::OPEN_FILE;
                        append_string(request_payload, _file_path);
                        return 2 + _file_path.size();

                    case step::PATCH:
                    {
                        const auto &chip = _chip->info();
                        command = openflash::command::PATCH_SAVE;
                        append_u32(request_payload, _patch_saves ? chip.size : 0);
                        append_u32(request_payload + 4, _patch_saves ? chip.save_block_size : 0);
                        append_u32(request_payload + 8, _patch_saves ? chip.bank_size : 0);
                        append_u16(request_payload + 12, save_buttons);
                        return 14;
                    }

                    case step::READ:
                        return prepare_read(command);

                    case step::OPEN_CART:
                        command = openflash::command::OPEN_CART;
                        append_u32(request_payload, multi_cart::get_owner().key);
                        append_u32(request_payload + 4, multi_cart::get_owner().generation);
                        multi_cart::get_mapper_bytes(request_payload + 8);
                        return 12;

                    case step::PLAN:
                        command = openflash::command::PLAN_CART;
                        return prepare_plan_request();

                    case step::CLOSE_CART:
                        command = openflash::command::CLOSE_CART;
                        return 0;

                    default:
                        command = openflash::command::END_FILE;
                        return 0;
                }
            }

            int process_info_api::prepare_plan_request()
            {
                const auto action = get_cart_action();
                const auto &choice = flash_context::instance().get_cart_choice();
                append_u8(request_payload, static_cast<uint8_t>(action));

                if (action == openflash::cart_action::INSTALL || !choice)
                    return 1;

                append_u8(request_payload + 1, _plan_confirmed);

                if (action == openflash::cart_action::ERASE)
                {
                    append_u32(request_payload + 2, choice->game_key);
                    return 6;
                }

                append_u8(request_payload + 2, _current_process_infos->type == process_type::CART_FULL_RESTORE);
                append_string(request_payload + 3, choice->backup_path);
                return 5 + choice->backup_path.size();
            }

            int process_info_api::prepare_write(openflash::command &command, const uint8_t *&fast_data)
            {
                const uint32_t max_block_size = fast() ? fast_block_size : data_size;
                const uint32_t remaining = _size - _offset;

                _block_size = static_cast<int>(remaining < max_block_size ? remaining : max_block_size);
                append_u32(request_payload, _offset);

                if (!fast())
                {
                    command = openflash::command::WRITE_FILE;
                    read_content(_offset, request_payload + offset_size, _block_size);
                    return offset_size + _block_size;
                }

                command = openflash::command::WRITE_FAST;
                append_u16(request_payload + 4, static_cast<uint16_t>(_block_size));
                append_u16(request_payload + 6, fast_clocks_khz[_clock_index]);

                if (_current_process_infos->type == process_type::DUMPING && !_multi_cart)
                    fast_data = cart_reader::rom_data(_offset);
                else
                {
                    read_content(_offset, data_buffer, _block_size);
                    fast_data = data_buffer;
                }

                return 8;
            }

            int process_info_api::prepare_read(openflash::command &command)
            {
                const uint32_t max_block_size = fast() ? fast_block_size : data_size;
                const uint32_t remaining = read_limit() - _buffer_end;

                _block_size = static_cast<int>(remaining < max_block_size ? remaining : max_block_size);
                append_u32(request_payload, _buffer_end - _file_start);
                append_u16(request_payload + 4, static_cast<uint16_t>(_block_size));

                if (!fast())
                {
                    command = openflash::command::READ_FILE;
                    return 6;
                }

                command = openflash::command::READ_FAST;
                append_u16(request_payload + 6, fast_clocks_khz[_clock_index]);
                return 8;
            }

            void process_info_api::send_request()
            {
                auto command = openflash::command::END_FILE;
                const uint8_t *fast_data = nullptr;
                const int size = prepare_request(command, fast_data);

                --_attempts_left;
                _frames_left = reply_timeout_frames;
                _request_command = command;
                _request_sequence = gba::sequence_number;
                gba::send_packet(request_payload, static_cast<uint16_t>(size), command);

                bool transferred = true;
                _data_damaged = false;

                if (fast_data)
                    transferred = send_fast_block(fast_data, _block_size);
                else if (command == openflash::command::READ_FAST)
                {
                    transferred = receive_fast_block(data_buffer + (_buffer_end - _buffer_start), _block_size);
                    _data_damaged = !transferred;
                }

                if (!transferred)
                {
                    // No clock from the ESP32, or damaged data. Ask again in the next frame.
                    fast_block_failed();
                    _attempts_left = max_attempts;
                    _frames_left = 1;
                }
            }

            void process_info_api::fail(const bn::string_view &error)
            {
                // An early END_FILE makes the ESP32 delete the partial file.
                if (_step == step::BEGIN || _step == step::WRITE)
                    gba::send_packet(request_payload, 0, openflash::command::END_FILE);

                // Leave the cartridge ready for its own menu. The ESP32 keeps its note when that fails.
                if (_multi_cart && multi_cart::started() && multi_cart::finish())
                    gba::send_packet(request_payload, 0, openflash::command::CLOSE_CART);

                _step = step::IDLE;
                _error = error;
                _changed = true;
            }

            // A text of the ESP32 follows its size at this offset.
            void process_info_api::read_message(int offset)
            {
                const auto &payload = gba::received_packet.payload;
                _message.clear();

                for (int i = offset + 2; i < payload.size() && _message.size() < _message.max_size(); ++i)
                    _message.push_back(static_cast<char>(payload[i]));
            }

            // Returns true when there is nothing more to do with this reply.
            bool process_info_api::handle_problem(openflash::status reply)
            {
                const auto &payload = gba::received_packet.payload;

                switch (reply)
                {
                    case openflash::status::OK:
                        return false;

                    case openflash::status::TRANSFER_ERROR:
                        fast_block_failed();
                        go_to(step::WRITE);
                        return true;

                    case openflash::status::NOT_READY:
                        fail(messages::sd_not_ready);
                        return true;

                    case openflash::status::INVALID_COMMAND:
                        fail(messages::update_esp32);
                        return true;

                    case openflash::status::NOT_FINISHED_YET:
                        if (_step == step::PLAN && payload.size() > 4 && !_plan_confirmed)
                        {
                            read_message(2);
                            _confirming_plan = true;
                            ask(_message);
                            return true;
                        }

                        // A question that was already accepted needs no terminal.
                        if (_step == step::PLAN && payload.size() == 2)
                            set_status(get_plan_status(static_cast<openflash::plan_state>(payload[1])));

                        if (_step == step::PLAN || _step == step::PATCH)
                        {
                            go_to(_step);
                            return true;
                        }

                        break;

                    default:
                        break;
                }

                // The ESP32 knows the reason.
                if (_step == step::PLAN && reply == openflash::status::ERROR && payload.size() > 3)
                {
                    read_message(1);
                    fail(_message);
                    return true;
                }

                const bool reading = _step == step::OPEN || _step == step::PATCH || _step == step::READ;
                fail(reading ? messages::rom_read_failed : messages::sd_write_failed);
                return true;
            }

            void process_info_api::handle_reply()
            {
                const auto &payload = gba::received_packet.payload;

                if (handle_problem(payload.empty() ? openflash::status::ERROR
                                                   : static_cast<openflash::status>(payload[0])))
                    return;

                switch (_step)
                {
                    case step::OPEN_CART:
                        start_cart_session();
                        break;

                    case step::PLAN:
                        read_cart_plan();
                        break;

                    case step::CLOSE_CART:
                        finish_cart_session();
                        break;

                    case step::BEGIN:
                    {
                        // The ESP32 picks another name when the file already exists.
                        size_t offset = 1;

                        if (payload.size() > 3)
                            gba::read_string(payload.data(), offset, _file_path);

                        _changed = true;
                        go_to(step::WRITE);
                        break;
                    }

                    case step::WRITE:
                        fast_block_arrived();
                        _offset += _block_size;
                        update_progress();

                        if (_offset == _size && only_reads_cart(_current_process_infos->type))
                            set_status(process_status::FINISHING);
                        else if (is_cart_backup(_current_process_infos->type))
                            set_status(get_backup_status(_current_process_infos->type, _offset));

                        go_to(_offset < _size ? step::WRITE : step::END);
                        break;

                    case step::END:
                        if (_multi_cart)
                            backup_complete();
                        else
                            complete();

                        break;

                    case step::OPEN:
                        file_opened();
                        break;

                    case step::PATCH:
                        read_save_layout();
                        break;

                    case step::READ:
                        data_arrived();
                        break;

                    default:
                        break;
                }
            }

            void process_info_api::file_opened()
            {
                const auto &payload = gba::received_packet.payload;
                size_t offset = 1;
                uint32_t file_size = 0;

                if (payload.size() != 5 || !gba::read_u32(payload.data(), offset, file_size) || file_size == 0)
                {
                    fail(messages::rom_read_failed);
                    return;
                }

                if (_current_process_infos->type == process_type::RESTORE_SAVE)
                {
                    const uint32_t save_size = cart_layout::save_size(multi_cart::get_active_class());

                    // Some emulators add a few bytes for the clock.
                    if (file_size < save_size || file_size > save_size + 16)
                    {
                        fail(messages::wrong_save_size);
                        return;
                    }

                    _file_start = cart_layout::fram_address;
                    set_progress_range(safety_backup_progress(process_type::RESTORE_SAVE), 100, save_size);
                    write_save_range(save_size);
                }
                else if (_multi_cart)
                {
                    if (file_size > cart_layout::bank_size)
                        fail(cart_messages::rom_too_big);
                    else
                        go_to(step::PLAN);
                }
                else if (file_size > _chip->info().size)
                    fail(messages::rom_too_big);
                else
                {
                    _size = file_size;
                    _file_end = (_size + 3) & ~3;
                    go_to(step::PATCH);
                }
            }

            void process_info_api::data_arrived()
            {
                // The ESP32 only reports that it sent the block, not that it arrived intact.
                if (_data_damaged)
                {
                    go_to(step::READ);
                    return;
                }

                fast_block_arrived();

                if (_request_command == openflash::command::READ_FILE)
                {
                    const auto &payload = gba::received_packet.payload;

                    if (payload.size() != 1 + _block_size)
                    {
                        fail(messages::rom_read_failed);
                        return;
                    }

                    std::memcpy(data_buffer + (_buffer_end - _buffer_start), payload.data() + 1, _block_size);
                }

                _buffer_end += _block_size;

                if (_writing_save)
                    write_save_data();
                else if (_checking_save)
                    check_installed_game();
                else
                    next_flash_step();
            }

            void process_info_api::update_progress()
            {
                // 100% is only reported once everything has been closed and checked. Going back to the
                // start of a flash block does not lower the progress.
                const int shift = _total > 0x100000 ? 10 : 0; // The product must fit into 32 bits
                const uint32_t range = _progress_end - _progress_start;
                const int progress = _progress_start + static_cast<int>((moved() >> shift) * range / (_total >> shift));

                if (progress > _current_process_infos->progress)
                {
                    _current_process_infos->progress = progress < 99 ? progress : 99;
                    _changed = true;
                }
            }

            void process_info_api::read_save_layout()
            {
                const auto &payload = gba::received_packet.payload;
                const auto patch = payload.size() < 2 ? openflash::save_patch::UNSUPPORTED
                                                      : static_cast<openflash::save_patch>(payload[1]);

                if (patch == openflash::save_patch::NO_SAVE)
                {
                    start_writing();
                    return;
                }

                if (patch == openflash::save_patch::UNSUPPORTED)
                {
                    _result = messages::done_without_save;
                    ask(messages::ask_without_save);
                    return;
                }

                constexpr int fixed_size = 15;

                if (payload.size() < fixed_size || payload[fixed_size - 1] == 0
                    || payload[fixed_size - 1] > openflash::max_save_areas
                    || payload.size() != fixed_size + payload[fixed_size - 1] * 4)
                {
                    fail(messages::update_esp32);
                    return;
                }

                size_t offset = 2;
                uint32_t code_size = 0;
                gba::read_u32(payload.data(), offset, _save.code_start);
                gba::read_u32(payload.data(), offset, code_size);
                gba::read_u32(payload.data(), offset, _save.area_size);
                _save.code_end = (_save.code_start + code_size + 3) & ~3;
                _save.area_count = payload[offset++];

                for (int i = 0; i < _save.area_count; ++i)
                    gba::read_u32(payload.data(), offset, _save.areas[i]);

                if (!save_layout_fits())
                {
                    // Ask for the unchanged game.
                    _save = save_layout();
                    _patch_saves = false;
                    go_to(step::PATCH);
                    return;
                }

                _checking_save = true;

                if (patch == openflash::save_patch::SAVE_WITH_BUTTONS)
                    _result = messages::done_save_buttons;

                // The save code needs RAM at the save address while the game runs, but no battery.
                if (cart_reader::find_flash_chip() == cart_reader::save_chip::SRAM)
                    go_to(step::READ);
                else
                    ask(messages::ask_without_ram);
            }

            // The save code erases blocks of one size, so smaller ones at the end of a chip are no use.
            bool process_info_api::save_layout_fits() const
            {
                const auto &chip = _chip->info();

                if (_save.code_end > chip.size)
                    return false;

                for (int i = 0; i < _save.area_count; ++i)
                {
                    const uint32_t start = _save.areas[i];

                    if (start >= chip.size || _save.area_size > chip.size - start)
                        return false;

                    const auto block = _chip->find_block(start);

                    if (block.start != start || block.end - start < chip.save_block_size)
                        return false;
                }

                return true;
            }

            void process_info_api::ask(const bn::string_view &question)
            {
                _question = question;
                _step = step::ASK;
                _changed = true;
            }

            // The start of the game and the save code tell which game is installed. When both are the
            // same, the save areas belong to this game and stay. They are erased before these parts are
            // written, so this is also right after a flash that was interrupted.
            void process_info_api::check_installed_game()
            {
                const auto *data = reinterpret_cast<const uint32_t *>(data_buffer);
                const int size = static_cast<int>(_buffer_end - _buffer_start);
                const bool same = cart_content::compare(_chip->map(_buffer_start), data, size)
                                  == cart_content::state::SAME;

                if (same && _buffer_end < _save.code_end)
                {
                    _buffer_start = _buffer_start < _save.code_start ? _save.code_start : _buffer_end;
                    _buffer_end = _buffer_start;
                    go_to(step::READ);
                    return;
                }

                _checking_save = false;

                if (same)
                {
                    start_writing();
                    return;
                }

                _save_area = 0;
                set_status(process_status::ERASING_SAVE);
                erase_next_save_area();
            }

            void process_info_api::erase_next_save_area()
            {
                if (_save_area == _save.area_count)
                {
                    start_writing();
                    return;
                }

                const uint32_t start = _save.areas[_save_area++];

                // Short, so the progress bar only starts with the game.
                set_progress_range(0, 0, _save.area_size);
                erase_range(start, start + _save.area_size);
            }

            // Both must be borders of flash blocks.
            void process_info_api::erase_range(uint32_t start, uint32_t end)
            {
                _offset = start;
                _size = end;
                _part_start = start;
                _erases_left = max_block_erases;
                _step = step::ERASE_RANGE;
            }

            void process_info_api::erase_next_block()
            {
                const auto block = _chip->find_block(_offset);
                const int size = static_cast<int>(block.end - block.start);

                if (_erasing)
                {
                    const auto status = wait_for_erase(block.start);

                    if (status == erase_status::BUSY)
                        return;

                    if (status == erase_status::FAILED)
                        log_flash_error(*_chip, messages::cart_erase_failed, _erases_left);
                }

                // Blank blocks need no erase, which would only wear out the chip.
                if (!cart_content::is_blank(_chip->map(block.start), size))
                {
                    start_erase(block.start, messages::cart_erase_failed);
                    return;
                }

                if (_erases_left == max_block_erases)
                    _already_blank += size;

                _erases_left = max_block_erases;
                _offset = block.end;
                update_progress();

                if (_offset < _size)
                    return;

                if (_multi_cart)
                    finish_range();
                else
                    erase_next_save_area();
            }

            void process_info_api::start_writing()
            {
                if (_multi_cart)
                {
                    _write_start = _timer.elapsed_ticks();
                    next_part();
                    return;
                }

                const uint32_t end = _file_end > _save.code_end ? _file_end : _save.code_end;
                _offset = 0;
                _part_status = process_status::WRITING_CART;
                set_progress_range(0, 100, end);
                write_range(0, end);
            }

            // The start must be the start of a flash block.
            void process_info_api::write_range(uint32_t start, uint32_t end)
            {
                _size = end;
                _offset = start;
                _part_start = start;
                _buffer_start = start;
                _buffer_end = start;

                if (_multi_cart)
                    _file_end = end;

                set_status(_part_status);
                skip_unused_blocks();
                next_flash_step();
            }

            // End of the data that belongs into a flash block, or its start when there is none.
            uint32_t process_info_api::data_end(const flash_block &block) const
            {
                for (int i = 0; i < _save.area_count; ++i)
                    if (block.start >= _save.areas[i] && block.start - _save.areas[i] < _save.area_size)
                        return block.start;

                uint32_t end = _file_end > block.start ? _file_end : block.start;

                if (_save.code_start < block.end && _save.code_end > end)
                    end = _save.code_end;

                return end < block.end ? end : block.end;
            }

            void process_info_api::skip_unused_blocks()
            {
                while (_offset < _size)
                {
                    const auto block = _chip->find_block(_offset);

                    if (data_end(block) > _offset)
                        return;

                    _offset = block.end;
                }
            }

            // Everything in memory belongs to one flash block. The ESP32 fills gaps with 0xFF.
            uint32_t process_info_api::read_limit() const
            {
                const uint32_t buffer_limit = _buffer_start + data_buffer_size;

                if (_writing_save)
                    return _size < buffer_limit ? _size : buffer_limit;

                const uint32_t limit = data_end(_chip->find_block(_buffer_start));

                return limit < buffer_limit ? limit : buffer_limit;
            }

            // Also stops the process when the chip needs far too long.
            erase_status process_info_api::wait_for_erase(uint32_t offset)
            {
                const auto status = _chip->get_erase_status(offset);

                if (status != erase_status::BUSY)
                    _erasing = false;
                else if (_timer.elapsed_ticks() - _erase_start > erase_timeout_ticks)
                    fail(messages::cart_erase_failed);

                return status;
            }

            void process_info_api::next_flash_step()
            {
                if (_erasing)
                {
                    const uint32_t block = _chip->find_block(_offset).start;

                    if (wait_for_erase(block) == erase_status::FAILED)
                    {
                        retry_block(block, messages::cart_erase_failed);
                        return;
                    }

                    if (_step == step::IDLE)
                        return;
                }

                // The first bytes on a multi-game cartridge are its game list.
                if (_check_list && _offset == 0)
                {
                    constexpr uint32_t list_end = cart_layout::config_offset + sizeof(cart_layout::config);

                    if (_buffer_end < list_end)
                    {
                        go_to(step::READ);
                        return;
                    }

                    if (!_plan.accepts_list(
                            *reinterpret_cast<const cart_layout::config *>(data_buffer + cart_layout::config_offset)))
                    {
                        fail(messages::plan_refused);
                        return;
                    }

                    _check_list = false;
                }

                if (!_erasing)
                {
                    if (_offset < _buffer_end)
                    {
                        _step = step::PROGRAM;
                        return;
                    }

                    _buffer_start = _offset;
                    _buffer_end = _offset;
                }

                // The link does not touch the cartridge, so it can be used while the chip erases.
                if (_buffer_end < read_limit())
                    go_to(step::READ);
                else
                    _step = step::WAIT_FOR_ERASE;
            }

            void process_info_api::flash_data()
            {
                set_status(_part_status);

                const auto *data = reinterpret_cast<const uint32_t *>(data_buffer + (_offset - _buffer_start));
                const auto block = _chip->find_block(_offset);
                const uint32_t remaining = _buffer_end - _offset;
                const int size = static_cast<int>(remaining < fast_block_size ? remaining : fast_block_size);

                if (_offset == block.start)
                    _block_checksum = cart_content::checksum();

                // Parts that already match are left alone. This saves time and wear.
                const auto content = cart_content::compare(_chip->map(_offset), data, size);

                if (content == cart_content::state::DIFFERENT)
                {
                    if (_erases_left == max_block_erases)
                        erase_block(block.start, messages::cart_erase_failed);
                    else
                        retry_block(block.start, messages::cart_erase_failed);

                    return;
                }

                if (content == cart_content::state::BLANK && !_chip->program(_offset, data, size))
                {
                    retry_block(block.start, messages::cart_write_failed);
                    return;
                }

                cart_content::add_to_checksum(_block_checksum, data, size);
                _offset += size;

                if (_offset == data_end(block))
                {
                    // Read the finished block once more, in case a write changed another address.
                    const int block_size = static_cast<int>(_offset - block.start);

                    if (!(cart_content::get_checksum(_chip->map(block.start), block_size) == _block_checksum))
                    {
                        retry_block(block.start, messages::cart_verify_failed);
                        return;
                    }

                    _erases_left = max_block_erases;
                    _offset = block.end;
                    skip_unused_blocks();
                }

                if (_offset < _size)
                {
                    update_progress();
                    next_flash_step();
                    return;
                }

                finish_range();
            }

            bool process_info_api::start_erase(uint32_t block, const bn::string_view &error)
            {
                if (_erases_left == 0)
                {
                    fail(error);
                    return false;
                }

                --_erases_left;

                if (!_chip->start_erase(block))
                {
                    log_flash_error(*_chip, "Cart unlock failed", _erases_left);
                    fail(messages::cart_erase_failed);
                    return false;
                }

                _erasing = true;
                _erase_start = _timer.elapsed_ticks();
                return true;
            }

            // Erases a flash block and starts it again from its first byte.
            void process_info_api::erase_block(uint32_t block, const bn::string_view &error)
            {
                if (!start_erase(block, error))
                    return;

                if (_part_status == process_status::WRITING_CART)
                    set_status(process_status::ERASING_CART);

                _offset = block;

                // Keep the data in memory when it is the start of this block.
                if (_buffer_start != block)
                {
                    _buffer_start = block;
                    _buffer_end = block;
                }

                next_flash_step();
            }

            void process_info_api::retry_block(uint32_t block, const bn::string_view &error)
            {
                log_flash_error(*_chip, error, _erases_left);
                _chip->use_safe_writes();
                erase_block(block, error);
            }

            bool process_info_api::receive_reply()
            {
                const int start = _timer.elapsed_ticks();

                do
                {
                    while (gba::receive_packet(gba::received_packet))
                        if (gba::received_packet.cmd == _request_command
                            && gba::received_packet.sequence_number == _request_sequence)
                            return true;
                } while (_timer.elapsed_ticks() - start < reply_wait_ticks);

                return false;
            }

            // False when there is nothing to do until the ESP32 answers.
            bool process_info_api::run_step()
            {
                if (_step == step::PROGRAM)
                {
                    flash_data();
                    return true;
                }

                if (_step == step::WAIT_FOR_ERASE)
                {
                    next_flash_step();
                    return true;
                }

                if (_step == step::ERASE_RANGE)
                {
                    erase_next_block();
                    return true;
                }

                if (_step == step::ASK)
                    return false;

                if (receive_reply())
                {
                    handle_reply();
                    return true;
                }

                if (--_frames_left <= 0)
                {
                    if (_attempts_left > 0)
                        send_request();
                    else
                        fail(messages::no_answer);
                }

                return false;
            }
#endif

            void process_info_api::update()
            {
#ifdef USEMOCK
                if (!_loading)
                    return;

                if (_mock_frames > 0)
                {
                    _mock_frames--;
                    return;
                }

                if (!_current_process_infos.has_value())
                    BN_ERROR("Process infos is nullopt");

                if (_current_process_infos->progress < 100)
                    _current_process_infos->progress++;

                _current_process_infos->speed = process_random.get_int(500);
                _loading = false;
                _response_ready = true;
#else
                if (_step != step::IDLE)
                {
                    const int start = _timer.elapsed_ticks();

                    while (run_step() && _step != step::IDLE && _timer.elapsed_ticks() - start < update_ticks
                           && !cancel_button_down())
                    {
                    }

                    const int seconds = _timer.elapsed_ticks() / bn::timers::ticks_per_second();

                    if (seconds != _elapsed_seconds)
                    {
                        _elapsed_seconds = seconds;
                        _current_process_infos->elapsed_time = {seconds / 60, seconds % 60};
                        _changed = true;

                        // The time before the first write does not count.
                        const int busy_ticks = _timer.elapsed_ticks() - _write_start;
                        const int busy_seconds = busy_ticks / bn::timers::ticks_per_second();

                        if (busy_seconds > 0)
                            _current_process_infos->speed = static_cast<int>((moved() - _already_blank) / 1024)
                                                            / busy_seconds;
                    }
                }

                // Redrawing the text takes time away from the transfer, so only do it when it changed.
                if (_loading && _changed)
                {
                    _changed = false;
                    _loading = false;
                    _response_ready = true;
                }
#endif
            }

            bool process_info_api::response_available() const
            {
                return _response_ready && _current_process_infos.has_value();
            }

            const process_infos &process_info_api::get_process_infos_response() const
            {
                if (!_current_process_infos.has_value())
                    BN_ERROR("Process infos is nullopt");

                return *_current_process_infos;
            }

            const bn::string_view process_info_api::get_file_path() const
            {
                return _file_path;
            }

            const bn::string_view &process_info_api::get_error() const
            {
                return _error;
            }

            const bn::string_view &process_info_api::get_question() const
            {
                return _question;
            }

            void process_info_api::accept_question()
            {
                _question = bn::string_view();
#ifndef USEMOCK
                if (_confirming_plan)
                {
                    _confirming_plan = false;
                    _plan_confirmed = true;
                    go_to(step::PLAN);
                }
                else if (_checking_save)
                    go_to(step::READ);
                else
                    start_writing();
#endif
            }

            const bn::string_view &process_info_api::get_result() const
            {
                return _result;
            }

            void process_info_api::request_process_infos_reset()
            {
#ifdef USEMOCK
                _mock_frames = 0;
#else
                if (_step != step::IDLE)
                    fail("Stopped");
#endif
                _loading = false;
                _response_ready = false;
                _error = bn::string_view();
                _question = bn::string_view();
                _result = bn::string_view();
                _current_process_infos.reset();
            }
        }
    }
}
