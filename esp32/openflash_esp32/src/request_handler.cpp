#include "fast_link.h"
#include "protocol.h"
#include "utilities.h"
#include "config/config.h"
#include "request_handler.h"

#include <Arduino.h>

#include <algorithm>
#include <cstdio>
#include <utility>

namespace openflash
{
    namespace esp32
    {
        namespace
        {
            // LIST_FILES: status, u16 size and u16 number of entries. Each entry: type, u32 size, path
            // with its u16 length. After the last entry the u16 number of all files.
            constexpr size_t file_list_header_size = 5;
            constexpr size_t file_entry_fixed_size = 7;
            constexpr size_t file_list_total_size = 2;

            protocol make_response(const protocol &request, std::vector<uint8_t> payload)
            {
                protocol response;
                response.sequence_number = request.sequence_number;
                response.cmd = request.cmd;
                response.payload = std::move(payload);
                return response;
            }

            protocol make_response(const protocol &request, status result, const std::vector<uint8_t> &data = {})
            {
                std::vector<uint8_t> payload = {static_cast<uint8_t>(result)};
                payload.insert(payload.end(), data.begin(), data.end());
                return make_response(request, std::move(payload));
            }

            bool valid_fast_block(uint16_t size, uint16_t clock_khz)
            {
                return size != 0 && size % 4 == 0 && size <= fast_block_size && clock_khz >= 100 && clock_khz <= 2000;
            }
        }

        request_handler::request_handler(i_filesystem &filesystem, i_fast_link *fast_link) :
            _filesystem(filesystem),
            _fast_link(fast_link),
            _reader(filesystem),
            _save_patcher(filesystem),
            _cart(filesystem, _reader, _save_patcher)
        {
        }

        std::vector<protocol> request_handler::handle(const protocol &request)
        {
            std::vector<uint8_t> data; // Follows after the status
            status result = status::OK;

            switch (request.cmd)
            {
                case command::PING:
                    result = request.payload.empty() ? status::OK : status::INVALID_PAYLOAD;
                    break;

                case command::LIST_FILES:
                    return handle_list_files(request);

                case command::GET_ROM_INFO:
                    result = handle_get_rom_info(request, data);
                    break;

                case command::BEGIN_FILE:
                    result = handle_begin_file(request, data);
                    break;

                case command::WRITE_FILE:
                    result = handle_write_file(request);
                    break;

                case command::WRITE_FAST:
                    result = handle_write_fast(request);
                    break;

                case command::END_FILE:
                    result = handle_end_file();
                    break;

                case command::OPEN_FILE:
                    result = handle_open_file(request, data);
                    break;

                case command::PATCH_SAVE:
                    result = handle_patch_save(request, data);
                    break;

                case command::READ_FILE:
                    result = handle_read_file(request, data);
                    break;

                case command::READ_FAST:
                    result = handle_read_fast(request);
                    break;

                case command::GET_JOB:
                    append_u8(data, static_cast<uint8_t>(_cart.take_job()));
                    break;

                case command::OPEN_CART:
                    result = handle_open_cart(request, data);
                    break;

                case command::CLOSE_CART:
                    _cart.close_cart();
                    break;

                case command::PLAN_CART:
                    result = handle_plan_cart(request, data);
                    break;

                case command::DEBUG:
                    return {make_response(request, request.payload)}; // For the terminal

                default:
                    result = status::INVALID_COMMAND;
                    break;
            }

            return {make_response(request, result, data)};
        }

        std::vector<protocol> request_handler::handle_list_files(const protocol &request)
        {
            size_t offset = 0;
            std::string path;
            std::vector<file_entry> files;

            if (!read_string(request.payload, offset, path))
                return {make_response(request, status::INVALID_PAYLOAD)};

            if (!_filesystem.ready())
            {
                Serial.println("Filesystem not ready!");
                return {make_response(request, status::NOT_READY)};
            }

            if (!_filesystem.list_directory(path, files))
            {
                Serial.println(("Folder not found: " + path).c_str());
                return {make_response(request, status::NOT_FOUND)};
            }

            Serial.println((path + ": " + std::to_string(files.size()) + " files").c_str());

            // As many files in each packet as fit.
            std::vector<protocol> responses;
            std::vector<uint8_t> entries;
            uint16_t count = 0;

            const auto add_response = [&](status result)
            {
                std::vector<uint8_t> data;
                append_u16(data, static_cast<uint16_t>(entries.size()));
                append_u16(data, count);
                data.insert(data.end(), entries.begin(), entries.end());

                // The last packet ends with the total, so the GBA notices when an earlier one got lost.
                if (result == status::OK)
                    append_u16(data, static_cast<uint16_t>(files.size()));

                responses.push_back(make_response(request, result, data));
                entries.clear();
                count = 0;
            };

            for (const auto &file : files)
            {
                const size_t size = file_entry_fixed_size + file.path.size();

                if (count > 0
                    && file_list_header_size + entries.size() + size + file_list_total_size > config.max_payload_size)
                    add_response(status::NOT_FINISHED_YET);

                append_u8(entries, static_cast<uint8_t>(file.type));
                append_u32(entries, file.size);
                append_string(entries, file.path);
                count++;
            }

            add_response(status::OK);
            return responses;
        }

        status request_handler::handle_get_rom_info(const protocol &request, std::vector<uint8_t> &data)
        {
            size_t offset = 0;
            std::string path;

            if (!read_string(request.payload, offset, path) || offset != request.payload.size())
                return status::INVALID_PAYLOAD;

            if (!_filesystem.ready())
                return status::NOT_READY;

            if (_filesystem.read_rom_header(path, data))
                return status::OK;

            data.clear();
            return status::NOT_FOUND;
        }

        std::string request_handler::free_path(const std::string &path)
        {
            if (!_filesystem.exists(path))
                return path;

            const size_t dot = path.rfind('.');
            const std::string base = path.substr(0, dot);
            const std::string extension = dot == std::string::npos ? "" : path.substr(dot);

            for (int number = 2; number < 1000; number++)
            {
                const std::string candidate = base + "_" + std::to_string(number) + extension;

                if (!_filesystem.exists(candidate))
                    return candidate;
            }

            return "";
        }

        void request_handler::discard_file()
        {
            if (!_receiving)
                return;

            _receiving = false;
            _filesystem.close_file();
            _filesystem.remove_file(_temporary_path);
        }

        status request_handler::handle_begin_file(const protocol &request, std::vector<uint8_t> &data)
        {
            size_t offset = 0;
            uint32_t size = 0;
            std::string path;

            if (!read_u32(request.payload, offset, size) || !read_string(request.payload, offset, path)
                || offset != request.payload.size() || size == 0 || path.empty() || path[0] != '/')
                return status::INVALID_PAYLOAD;

            if (!_filesystem.ready())
                return status::NOT_READY;

            // Also covers a repeated BEGIN_FILE after its reply got lost.
            discard_file();
            _end_status = status::ERROR;

            _receiving_cart = path == cart_layout::backup_path;
            _final_path = _receiving_cart ? _cart.new_backup_path() : free_path(path);

            if (_final_path.empty())
                return status::ERROR;

            _temporary_path = _final_path + ".part";

            if (!_filesystem.create_file(_temporary_path))
                return status::ERROR;

            _file_size = size;
            _written = 0;
            _receiving = true;
            append_string(data, _final_path);
            return status::OK;
        }

        status request_handler::handle_write_file(const protocol &request)
        {
            size_t position = 0;
            uint32_t offset = 0;

            if (!_receiving)
                return status::ERROR;

            if (!read_u32(request.payload, position, offset) || position == request.payload.size())
                return status::INVALID_PAYLOAD;

            return store_block(offset,
                               request.payload.data() + position,
                               static_cast<uint32_t>(request.payload.size() - position));
        }

        status request_handler::handle_write_fast(const protocol &request)
        {
            size_t position = 0;
            uint32_t offset = 0;
            uint16_t size = 0;
            uint16_t clock_khz = 0;

            if (!_fast_link)
                return status::INVALID_COMMAND;

            if (!_receiving)
                return status::ERROR;

            if (!read_u32(request.payload, position, offset) || !read_u16(request.payload, position, size)
                || !read_u16(request.payload, position, clock_khz) || position != request.payload.size()
                || !valid_fast_block(size, clock_khz))
                return status::INVALID_PAYLOAD;

            const size_t word_count = size / 4;
            std::vector<uint32_t> words(word_count + 1);
            _fast_link->receive(words.data(), words.size(), clock_khz);

            uint32_t crc = fast_crc_start;

            for (size_t i = 0; i < word_count; i++)
                crc = update_fast_crc(crc, words[i]);

            if (crc != words[word_count])
            {
                char text[128];
                snprintf(text,
                         sizeof(text),
                         "Fast link: damaged block at %u kHz, offset %lu, data %08lX %08lX, CRC %08lX, expected %08lX",
                         clock_khz,
                         static_cast<unsigned long>(offset),
                         static_cast<unsigned long>(words[0]),
                         static_cast<unsigned long>(words[1]),
                         static_cast<unsigned long>(words[word_count]),
                         static_cast<unsigned long>(crc));
                Serial.println(text);
                return status::TRANSFER_ERROR;
            }

            // The ESP32 is little-endian like the GBA, so the words are already in file order.
            return store_block(offset, reinterpret_cast<const uint8_t *>(words.data()), size);
        }

        status request_handler::store_block(uint32_t offset, const uint8_t *data, uint32_t size)
        {
            if (offset > _written || size > _file_size - offset)
                return status::INVALID_PAYLOAD;

            // The GBA repeats a block when our reply got lost, maybe in smaller parts after a
            // change from the fast link to the UART. Only store what is not on the card yet.
            const uint32_t stored = _written - offset;

            if (stored >= size)
                return status::OK;

            if (!_filesystem.append_file(data + stored, size - stored))
            {
                discard_file();
                return status::ERROR;
            }

            _written += size - stored;
            return status::OK;
        }

        status request_handler::handle_end_file()
        {
            // A repeated END_FILE returns the first answer again.
            if (!_receiving)
                return _end_status;

            if (_written != _file_size)
            {
                discard_file();
                return _end_status;
            }

            _receiving = false;

            if (_filesystem.close_file() && _filesystem.rename_file(_temporary_path, _final_path))
                _end_status = status::OK;
            else
                _filesystem.remove_file(_temporary_path);

            if (_end_status == status::OK)
            {
                Serial.print("Backup saved: ");
                Serial.println(_final_path.c_str());

                if (!_previous_path.empty() && !_filesystem.exists(_previous_path))
                {
                    Serial.print("WARNING, the previous backup is gone: ");
                    Serial.println(_previous_path.c_str());
                }

                _previous_path = _final_path;

                if (_receiving_cart)
                    _cart.backup_finished(_final_path);
            }

            return _end_status;
        }

        status request_handler::handle_open_file(const protocol &request, std::vector<uint8_t> &data)
        {
            size_t offset = 0;
            std::string path;
            _input_size = 0;
            _save_patcher.reset();
            _cart.forget_plan();

            if (!read_string(request.payload, offset, path) || offset != request.payload.size())
                return status::INVALID_PAYLOAD;

            if (!_filesystem.ready())
                return status::NOT_READY;

            if (!_reader.use(path))
                return status::NOT_FOUND;

            _input_size = _reader.size();
            _input_path = path;
            append_u32(data, _input_size);
            return status::OK;
        }

        status request_handler::handle_patch_save(const protocol &request, std::vector<uint8_t> &data)
        {
            size_t offset = 0;
            GbasaveNorSaveTarget target;
            uint16_t buttons = 0;

            if (!read_u32(request.payload, offset, target.capacity_bytes)
                || !read_u32(request.payload, offset, target.erase_block_bytes)
                || !read_u32(request.payload, offset, target.rww_bank_bytes)
                || !read_u16(request.payload, offset, buttons) || offset != request.payload.size())
                return status::INVALID_PAYLOAD;

            if (_input_size == 0 || !_reader.use(_input_path))
                return status::ERROR;

            const auto state = _save_patcher.check(_input_size, target, buttons);

            if (state == save_patcher::state::CHECKING)
                return status::NOT_FINISHED_YET;

            if (state == save_patcher::state::READ_ERROR)
                return status::ERROR;

            const auto *plan = _save_patcher.plan();

            if (!plan)
            {
                const bool no_save = state == save_patcher::state::NO_SAVE;
                append_u8(data, static_cast<uint8_t>(no_save ? save_patch::NO_SAVE : save_patch::UNSUPPORTED));
                return status::OK;
            }

            const bool with_buttons = plan->route == GBASAVE_NOR_PATCH_RWW_SRAM;
            append_u8(data,
                      static_cast<uint8_t>(with_buttons ? save_patch::SAVE_WITH_BUTTONS : save_patch::SAVE_AUTOMATICALLY));
            append_u32(data, plan->payload_offset);
            append_u32(data, plan->payload_bytes);
            append_u32(data, plan->storage_block_bytes);
            append_u8(data, plan->storage_count);

            for (int i = 0; i < plan->storage_count; i++)
                append_u32(data, plan->storage[i]);

            return status::OK;
        }

        status request_handler::handle_open_cart(const protocol &request, std::vector<uint8_t> &data)
        {
            size_t offset = 0;
            uint32_t key = 0;
            uint32_t generation = 0;

            if (!read_u32(request.payload, offset, key) || !read_u32(request.payload, offset, generation)
                || request.payload.size() != offset + 4)
                return status::INVALID_PAYLOAD;

            if (!_filesystem.ready())
                return status::NOT_READY;

            // Left over when the GBA was turned off during a backup.
            discard_file();
            data.assign(request.payload.begin() + offset, request.payload.end());
            return _cart.open_cart(key, generation, data.data()) ? status::OK : status::ERROR;
        }

        status request_handler::handle_plan_cart(const protocol &request, std::vector<uint8_t> &data)
        {
            const auto &payload = request.payload;

            if (payload.empty() || payload[0] > static_cast<uint8_t>(cart_action::ERASE))
                return status::INVALID_PAYLOAD;

            const auto action = static_cast<cart_action>(payload[0]);
            const bool on_screen = payload.size() > 1;
            cart_manager::screen_choice choice;

            if (on_screen)
            {
                size_t offset = 2;
                choice.confirmed = payload[1] != 0;

                if (action == cart_action::RESTORE && payload.size() > offset)
                {
                    choice.everything = payload[offset++] != 0;

                    if (!read_string(payload, offset, choice.backup_path) || choice.backup_path.empty())
                        return status::INVALID_PAYLOAD;
                }
                else if (action != cart_action::ERASE || !read_u32(payload, offset, choice.game_key))
                    return status::INVALID_PAYLOAD;

                if (offset != payload.size())
                    return status::INVALID_PAYLOAD;
            }

            if (action == cart_action::INSTALL && _input_size == 0)
                return status::INVALID_PAYLOAD;

            const status result = _cart.plan(action, _input_path, _input_size, on_screen ? &choice : nullptr);

            if (result == status::ERROR)
                append_string(data, _cart.get_error());
            else if (result == status::NOT_FINISHED_YET)
            {
                append_u8(data, static_cast<uint8_t>(_cart.get_plan_state()));

                if (_cart.get_plan_state() == plan_state::WAITING_FOR_ANSWER && !_cart.get_question().empty())
                    append_string(data, _cart.get_question());
            }

            if (result != status::OK)
                return result;

            const auto &plan = _cart.get_plan();
            append_u8(data, static_cast<uint8_t>(plan.patch));
            append_u8(data, static_cast<uint8_t>(plan.parts.size()));

            for (const auto &part : plan.parts)
            {
                append_u8(data, static_cast<uint8_t>(part.kind));
                append_u32(data, part.address);
                append_u32(data, part.size);
            }

            return status::OK;
        }

        cart_manager &request_handler::get_cart_manager()
        {
            return _cart;
        }

        status request_handler::load_block(uint32_t offset, uint8_t *data, uint32_t size)
        {
            if (_cart.ready())
                return _cart.read(offset, data, size) ? status::OK : status::ERROR;

            if (_input_size == 0 || !_reader.use(_input_path))
                return status::ERROR;

            const auto *plan = _save_patcher.plan();
            const uint32_t end = plan ? std::max(_input_size, plan->payload_offset + plan->payload_bytes) : _input_size;

            if (offset >= end)
                return status::ERROR;

            const uint32_t available = offset < _input_size ? std::min(size, _input_size - offset) : 0;

            // An erased cartridge reads as 0xFF, so use that after the end of the file.
            std::fill(data + available, data + size, 0xFF);

            if (available != 0 && !_filesystem.read_file(offset, data, available))
                return status::ERROR;

            return _save_patcher.apply(offset, data, size) ? status::OK : status::ERROR;
        }

        status request_handler::handle_read_file(const protocol &request, std::vector<uint8_t> &data)
        {
            size_t position = 0;
            uint32_t offset = 0;
            uint16_t size = 0;

            if (!read_u32(request.payload, position, offset) || !read_u16(request.payload, position, size)
                || position != request.payload.size() || size == 0 || size >= max_payload_size)
                return status::INVALID_PAYLOAD;

            data.resize(size);
            const status result = load_block(offset, data.data(), size);

            if (result != status::OK)
                data.clear();

            return result;
        }

        status request_handler::handle_read_fast(const protocol &request)
        {
            size_t position = 0;
            uint32_t offset = 0;
            uint16_t size = 0;
            uint16_t clock_khz = 0;

            if (!_fast_link)
                return status::INVALID_COMMAND;

            if (!read_u32(request.payload, position, offset) || !read_u16(request.payload, position, size)
                || !read_u16(request.payload, position, clock_khz) || position != request.payload.size()
                || !valid_fast_block(size, clock_khz))
                return status::INVALID_PAYLOAD;

            const size_t word_count = size / 4;
            std::vector<uint32_t> words(word_count + 1);
            const status result = load_block(offset, reinterpret_cast<uint8_t *>(words.data()), size);

            // The GBA hears nothing in this case and asks again, at the end over the UART.
            if (result != status::OK)
                return result;

            uint32_t crc = fast_crc_start;

            for (size_t i = 0; i < word_count; i++)
                crc = update_fast_crc(crc, words[i]);

            words[word_count] = crc;
            _fast_link->send(words.data(), words.size(), clock_khz);
            return status::OK;
        }
    }
}
