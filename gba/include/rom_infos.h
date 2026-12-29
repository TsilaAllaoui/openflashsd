#ifndef ROM_INFOS_H
#define ROM_INFOS_H

#include "bn_optional.h"
#include "bn_string.h"

#include "file_entry.h"
#include "save_infos.h"

namespace openflash
{
    namespace gba
    {
        struct rom_infos
        {
            bn::string<max_file_path_character> file_path;
            bn::string<12> name;
            bn::string<4> game_code;
            bn::string<2> maker_code;
            uint8_t complement_checksum;
            bool header_valid;
            save_type savetype;
            uint32_t file_size = 0; // Only for files on the SD card
        };
    }
}

#endif // ROM_INFOS_H
