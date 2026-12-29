#ifndef SD_FILESYSTEM_H
#define SD_FILESYSTEM_H

#include "i_filesystem.h"
#include <FS.h>

namespace openflash
{
    namespace esp32
    {
        class sd_filesystem : public i_filesystem
        {
        private:
            bool _ready = false;
            file_type get_file_type(const std::string &path, bool is_directory);

        public:
            bool begin();
            bool ready() const;
            bool list_directory(const std::string &path, std::vector<file_entry> &entries);
            bool read_rom_header(const std::string &path, std::vector<uint8_t> &header);
        };
    }
}

#endif