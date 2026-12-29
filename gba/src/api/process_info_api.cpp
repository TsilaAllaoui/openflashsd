#include "process_info_api.h"
#include "bn_assert.h"

#ifdef USEMOCK
#include "bn_random.h"
#else
#include "bn_common.h"
#include "bn_timers.h"

#include "cart_reader.h"
#include "communication/utilities.h"
#include "flash_context.h"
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

                BN_DATA_EWRAM_BSS uint8_t request_payload[offset_size + data_size];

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
                _current_process_infos->estimated_time = {0, 0};
                _current_process_infos->type = type;
                _current_process_infos->status =
                    type == process_type::DUMPING || type == process_type::BACKUP_SAVE ? process_status::READING
                                                                                       : process_status::WRITING;
                _file_path.clear();
                _error = bn::string_view();
                _loading = false;
                _response_ready = false;
#ifdef USEMOCK
                _mock_frames = 0;
#else
                _step = step::IDLE;
                _offset = 0;
                _elapsed_seconds = 0;
                _changed = true;

                if (type != process_type::DUMPING && type != process_type::BACKUP_SAVE)
                {
                    fail("Not implemented yet");
                    return;
                }

                const auto cart = flash_context::instance().get_current_cart_infos();

                if (!cart.has_value() || !cart->cart_rom_infos.header_valid || cart->rom_size == 0)
                {
                    fail("No cartridge found");
                    return;
                }

                const bool dumping = type == process_type::DUMPING;
                _save_type = cart->cart_rom_infos.savetype;
                _size = dumping ? cart->rom_size : cart_reader::save_size(_save_type);

                if (_size == 0)
                {
                    fail("No save found");
                    return;
                }

                if (!dumping && (_save_type == save_type::FLASH_64K || _save_type == save_type::FLASH_128K))
                {
                    const auto chip = cart_reader::find_flash_chip();

                    if (chip == cart_reader::save_chip::MISSING)
                    {
                        fail("Save chip not found");
                        return;
                    }

                    // Only the first half would be readable, and half a save is worse than none.
                    if (chip == cart_reader::save_chip::SRAM && _save_type == save_type::FLASH_128K)
                    {
                        fail("Patched save, no backup");
                        return;
                    }

                    // A patched 64 KiB game: read it as plain memory, which FLASH_64K already does.
                }

                _file_path = dumping ? "/dump/" : "/saves/";
                append_file_name(_file_path, cart->cart_rom_infos.name);
                _file_path += "_";
                append_file_name(_file_path, cart->cart_rom_infos.game_code);
                _file_path += dumping ? ".gba" : ".sav";

                _timer.restart();
                go_to(step::BEGIN);
#endif
            }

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
            int process_info_api::block_size() const
            {
                const uint32_t remaining = _size - _offset;
                return remaining < static_cast<uint32_t>(data_size) ? static_cast<int>(remaining) : data_size;
            }

            void process_info_api::go_to(step next_step)
            {
                _step = next_step;
                _attempts_left = max_attempts;
                send_request();
            }

            void process_info_api::send_request()
            {
                auto command = openflash::command::END_FILE;
                int size = 0;

                if (_step == step::BEGIN)
                {
                    command = openflash::command::BEGIN_FILE;
                    append_u32(request_payload, _size);
                    append_string(request_payload + 4, _file_path);
                    size = 4 + 2 + _file_path.size();
                }
                else if (_step == step::WRITE)
                {
                    command = openflash::command::WRITE_FILE;
                    append_u32(request_payload, _offset);

                    if (_current_process_infos->type == process_type::DUMPING)
                        cart_reader::read_rom(_offset, request_payload + offset_size, block_size());
                    else
                        cart_reader::read_save(_save_type, _offset, request_payload + offset_size, block_size());

                    size = offset_size + block_size();
                }

                --_attempts_left;
                _frames_left = reply_timeout_frames;
                _request_sequence = gba::sequence_number;
                gba::send_packet(request_payload, static_cast<uint16_t>(size), command);
            }

            void process_info_api::fail(const bn::string_view &error)
            {
                // An early END_FILE makes the ESP32 delete the partial file.
                if (_step == step::BEGIN || _step == step::WRITE)
                    gba::send_packet(request_payload, 0, openflash::command::END_FILE);

                _step = step::IDLE;
                _error = error;
                _changed = true;
            }

            void process_info_api::handle_reply()
            {
                const auto &payload = gba::received_packet.payload;
                const auto reply = payload.empty() ? openflash::status::ERROR
                                                   : static_cast<openflash::status>(payload[0]);

                if (reply == openflash::status::NOT_READY)
                {
                    fail("SD card not ready");
                    return;
                }

                if (reply == openflash::status::INVALID_COMMAND)
                {
                    fail("Update the ESP32");
                    return;
                }

                if (reply != openflash::status::OK)
                {
                    fail("SD card write failed");
                    return;
                }

                if (_step == step::BEGIN)
                {
                    // The ESP32 picks another name when the file already exists.
                    size_t offset = 1;

                    if (payload.size() > 3)
                        gba::read_string(payload.data(), offset, _file_path);

                    _changed = true;
                    go_to(step::WRITE);
                }
                else if (_step == step::WRITE)
                {
                    const int old_progress = _current_process_infos->progress;
                    _offset += block_size();

                    // 100% is only reported once the ESP32 has closed the file.
                    const int progress = static_cast<int>(_offset * 100 / _size);
                    _current_process_infos->progress = progress < 99 ? progress : 99;

                    if (_current_process_infos->progress != old_progress)
                        _changed = true;

                    go_to(_offset < _size ? step::WRITE : step::END);
                }
                else
                {
                    _step = step::IDLE;
                    _current_process_infos->progress = 100;
                    _changed = true;
                }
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
                    const auto expected_command = _step == step::BEGIN   ? openflash::command::BEGIN_FILE
                                                  : _step == step::WRITE ? openflash::command::WRITE_FILE
                                                                         : openflash::command::END_FILE;
                    bool replied = false;

                    while (!replied && gba::receive_packet(gba::received_packet))
                        replied = gba::received_packet.cmd == expected_command
                                  && gba::received_packet.sequence_number == _request_sequence;

                    if (replied)
                        handle_reply();
                    else if (--_frames_left <= 0)
                    {
                        if (_attempts_left > 0)
                            send_request();
                        else
                            fail("No answer from ESP32");
                    }

                    const int seconds = _timer.elapsed_ticks() / bn::timers::ticks_per_second();

                    if (seconds != _elapsed_seconds)
                    {
                        _elapsed_seconds = seconds;
                        _current_process_infos->elapsed_time = {seconds / 60, seconds % 60};
                        _current_process_infos->speed = static_cast<int>(_offset / 1024) / seconds;
                        _changed = true;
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
                _current_process_infos.reset();
            }
        }
    }
}
