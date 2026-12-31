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
            fs::File _output;
            std::string _output_path;
            size_t _output_size = 0;
            fs::File _input;
            file_type get_file_type(const std::string &path, bool is_directory);

        public:
            bool begin();
            bool ready() const;
            bool list_directory(const std::string &path, std::vector<file_entry> &entries);
            bool read_rom_header(const std::string &path, std::vector<uint8_t> &header);
            bool exists(const std::string &path);
            bool create_file(const std::string &path);
            bool append_file(const uint8_t *data, size_t size);
            bool close_file();
            bool rename_file(const std::string &from, const std::string &to);
            void remove_file(const std::string &path);
            bool open_file(const std::string &path, uint32_t &size);
            bool read_file(uint32_t offset, uint8_t *data, size_t size);
        };
    }
}

#endif