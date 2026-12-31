#include "save_infos.h"
#include "api/filesystem_api.h"
#include "communication/gba_uart.h"
#include "communication/utilities.h"
#include "communication/packet_decoder.h"

#include "bn_common.h"

#ifdef USEMOCK
#include "mock/mocks.h"
#endif

namespace openflash
{
    namespace gba
    {
        namespace api
        {
#ifndef USEMOCK
            namespace
            {
                // A large folder needs about 0.4 s per packet, so 3 s without any packet means one is lost.
                constexpr int reply_timeout_frames = 180;
                constexpr int max_attempts = 3;
                constexpr int list_header_size = 5;
            }
#endif

            filesystem_api::filesystem_api() :
                _files(),
                _file_filter(),
                _loading(false),
                _response_ready(false),
                _files_missing(false)
#ifdef USEMOCK
                ,
                _mock_frames(0)
#else
                ,
                _path(),
                _received_count(0),
                _frames_left(0),
                _attempts_left(0),
                _request_sequence(0)
#endif
            {
            }

            BN_DATA_EWRAM filesystem_api filesystem_api::_instance;

            filesystem_api &filesystem_api::instance()
            {
                return _instance;
            }

            void filesystem_api::request_files(bn::optional<file_type> file_filter, const bn::string_view &payload)
            {
#ifndef USEMOCK
                // First, because the path can belong to a file in the old list.
                _path = payload;
#endif
                _file_filter = file_filter;
                _files.clear();
                _loading = true;
                _response_ready = false;
                _files_missing = false;

#ifdef USEMOCK
                _mock_frames = 30;
#else
                _attempts_left = max_attempts;
                send_request();
#endif
            }

#ifndef USEMOCK
            void filesystem_api::send_request()
            {
                _files.clear();
                _files_missing = false;
                _received_count = 0;
                _frames_left = reply_timeout_frames;
                --_attempts_left;
                _request_sequence = gba::sequence_number;

                bn::vector<uint8_t, max_file_path_character + 2> final_payload;

                final_payload.emplace_back(
                    static_cast<uint8_t>(_path.size() & 0xFF));

                final_payload.emplace_back(
                    static_cast<uint8_t>((_path.size() >> 8) & 0xFF));

                for (char byte : _path)
                    final_payload.emplace_back(static_cast<uint8_t>(byte));

                gba::send_packet(
                    final_payload.data(),
                    static_cast<uint16_t>(final_payload.size()),
                    openflash::command::LIST_FILES);
            }

            void filesystem_api::retry()
            {
                if (_attempts_left > 0)
                {
                    send_request();
                    return;
                }

                // Show what did arrive.
                _files_missing = true;
                finish();
            }

            void filesystem_api::finish()
            {
                _loading = false;
                _response_ready = true;
            }

            // Adds the files of the received packet. Returns false when files got lost on the way.
            bool filesystem_api::add_files()
            {
                const auto &payload = received_packet.payload;
                const size_t packet_size = static_cast<size_t>(payload.size());
                size_t offset = 1;
                uint16_t entries_size = 0;
                uint16_t file_count = 0;

                if (packet_size < list_header_size)
                    return false;

                gba::read_u16(payload.data(), offset, entries_size);
                gba::read_u16(payload.data(), offset, file_count);

                const size_t entries_end = offset + entries_size;

                if (entries_end > packet_size)
                    return false;

                for (int i = 0; i < file_count; ++i)
                {
                    uint32_t size = 0;
                    uint16_t path_length = 0;

                    // Type, size and path length
                    if (offset + 7 > entries_end)
                        return false;

                    const auto type = static_cast<file_type>(payload[offset++]);
                    gba::read_u32(payload.data(), offset, size);

                    size_t path_offset = offset;
                    gba::read_u16(payload.data(), offset, path_length);
                    offset += path_length;

                    if (offset > entries_end)
                        return false;

                    ++_received_count;

                    if (_file_filter.has_value() && type != *_file_filter && type != file_type::FOLDER)
                        continue;

                    bn::string<max_file_name_character_count> path;

                    // A path that is too long only hides this file, not the ones after it.
                    if (_files.full() || !gba::read_string(payload.data(), path_offset, path))
                    {
                        _files_missing = true;
                        continue;
                    }

                    _files.emplace_back(path, type, static_cast<int16_t>(_files.size()), -1, 0, size);
                }

                // The ESP32 ends its last packet with the total. The Lua server does not send it.
                if (offset == packet_size)
                    return true;

                uint16_t total = 0;
                return offset + 2 == packet_size && gba::read_u16(payload.data(), offset, total)
                       && total == _received_count;
            }
#endif

            void filesystem_api::update()
            {
                if (!_loading)
                    return;

#ifdef USEMOCK
                if (_mock_frames > 0)
                {
                    _mock_frames--;
                    return;
                }

                const auto &files = mock::mock_file_entries();

                for (const auto &file : files)
                {
                    if (_file_filter.has_value() &&
                        file.type != *_file_filter &&
                        file.type != file_type::FOLDER)
                    {
                        continue;
                    }

                    _files.emplace_back(file);
                }

                _loading = false;
                _response_ready = true;
#else
                while (gba::receive_packet(received_packet))
                {
                    // Late packets of an earlier attempt have another sequence number.
                    if (received_packet.cmd != openflash::command::LIST_FILES
                        || received_packet.sequence_number != _request_sequence)
                        continue;

                    const auto &payload = received_packet.payload;
                    const auto reply = payload.empty() ? openflash::status::ERROR
                                                       : static_cast<openflash::status>(payload[0]);

                    if (reply != openflash::status::OK && reply != openflash::status::NOT_FINISHED_YET)
                    {
                        _files_missing = true;
                        finish();
                        return;
                    }

                    if (!add_files())
                    {
                        retry();
                        return;
                    }

                    if (reply == openflash::status::OK)
                    {
                        finish();
                        return;
                    }

                    _frames_left = reply_timeout_frames;
                }

                if (--_frames_left <= 0)
                    retry();
#endif
            }

            bool filesystem_api::response_available() const
            {
                return _response_ready;
            }

            bool filesystem_api::files_missing() const
            {
                return _files_missing;
            }

            const bn::vector<file_entry, max_file_count> &filesystem_api::get_files_response() const
            {
                return _files;
            }
        }
    }
}
