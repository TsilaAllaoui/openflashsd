#include "rom_info_api.h"

#include "bn_vector.h"

#include "communication/utilities.h"

#ifdef USEMOCK
#include "mock/mocks.h"
#endif

namespace openflash
{
    namespace gba
    {
        namespace api
        {
            namespace
            {
                // About 5 seconds, so a lost packet cannot freeze the browser.
                [[maybe_unused]] constexpr int response_timeout_frames = 300;

                template <int MaxSize>
                void read_header_text(const uint8_t *header, int offset, bn::string<MaxSize> &text)
                {
                    for (int i = 0; i < MaxSize; ++i)
                    {
                        const uint8_t character = header[offset + i];

                        if (character < 32 || character > 126)
                            break;

                        text.push_back(static_cast<char>(character));
                    }
                }
            }

            rom_infos parse_rom_header(const uint8_t *header)
            {
                rom_infos infos;

                read_header_text(header, 0xA0, infos.name);
                read_header_text(header, 0xAC, infos.game_code);
                read_header_text(header, 0xB0, infos.maker_code);

                // Same check as the GBA BIOS: header bytes A0-BC against the byte at BD.
                uint8_t checksum = 0;

                for (int i = 0xA0; i < 0xBD; ++i)
                    checksum = static_cast<uint8_t>(checksum - header[i]);

                checksum = static_cast<uint8_t>(checksum - 0x19);

                infos.complement_checksum = header[0xBD];
                infos.header_valid = header[0xB2] == 0x96 && checksum == header[0xBD];

                // The header does not store the save type. Finding it means scanning the whole ROM.
                infos.savetype = save_type::UNKNOWN;

                return infos;
            }

            rom_info_api &rom_info_api::instance()
            {
                static rom_info_api api;
                return api;
            }

            void rom_info_api::request_rom_infos(const file_entry &file)
            {
                _current_rom_infos.reset();

#ifdef USEMOCK
                auto header = mock::get_gba_header(file.path);
                auto infos = mock::get_gba_file_info(header.data());
                infos.file_path = file.path;
                infos.file_size = file.size;
                _current_rom_infos.emplace(infos);
                _loading = false;
                _response_ready = true;
#else
                _file_path = file.path;
                _file_size = file.size;
                _loading = true;
                _response_ready = false;
                _frames_left = response_timeout_frames;

                bn::vector<uint8_t, max_file_path_character + 2> payload;
                payload.push_back(static_cast<uint8_t>(file.path.size() & 0xFF));
                payload.push_back(static_cast<uint8_t>((file.path.size() >> 8) & 0xFF));

                for (char character : file.path)
                    payload.push_back(static_cast<uint8_t>(character));

                // The ESP32 echoes this number, so a late reply to an older request is ignored.
                _request_sequence = gba::sequence_number;

                gba::send_packet(payload.data(),
                                 static_cast<uint16_t>(payload.size()),
                                 openflash::command::GET_ROM_INFO);
#endif
            }

            void rom_info_api::update()
            {
                if (!_loading)
                    return;

#ifndef USEMOCK
                while (gba::receive_packet(gba::received_packet))
                {
                    const auto &packet = gba::received_packet;

                    if (packet.cmd != openflash::command::GET_ROM_INFO || packet.sequence_number != _request_sequence)
                        continue;

                    const auto &payload = packet.payload;

                    if (payload.size() == 1 + static_cast<int>(rom_header_size)
                        && payload[0] == static_cast<uint8_t>(openflash::status::OK))
                    {
                        _current_rom_infos.emplace(parse_rom_header(payload.data() + 1));
                        _current_rom_infos->file_path = _file_path;
                        _current_rom_infos->file_size = _file_size;
                    }

                    _loading = false;
                    _response_ready = true;
                    return;
                }

                if (--_frames_left <= 0)
                {
                    _loading = false;
                    _response_ready = true;
                }
#endif
            }

            bool rom_info_api::response_available() const
            {
                return _response_ready;
            }

            const bn::optional<rom_infos> &rom_info_api::get_rom_infos_response() const
            {
                return _current_rom_infos;
            }
        }
    }
}
