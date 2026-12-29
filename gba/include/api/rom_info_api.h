#ifndef ROM_INFO_API_H
#define ROM_INFO_API_H

#include "bn_optional.h"

#include "rom_infos.h"

namespace openflash
{
    namespace gba
    {
        namespace api
        {
            // Reads the fields of a raw cartridge header (rom_header_size bytes).
            rom_infos parse_rom_header(const uint8_t *header);

            class rom_info_api
            {
            private:
                rom_info_api() = default;

                bn::optional<rom_infos> _current_rom_infos;
                bn::string<max_file_path_character> _file_path;
                uint32_t _file_size = 0;
                uint8_t _request_sequence = 0;
                int _frames_left = 0;
                bool _loading = false;
                bool _response_ready = false;

            public:
                ~rom_info_api() = default;
                static rom_info_api &instance();
                void request_rom_infos(const file_entry &file);
                void update();
                bool response_available() const;
                // Empty when the file could not be read or the ESP32 did not answer.
                const bn::optional<rom_infos> &get_rom_infos_response() const;
            };
        }
    }
}

#endif // ROM_INFO_API_H
