#ifndef MOCK_FILESYSTEM_H
#define MOCK_FILESYSTEM_H

#include <map>

#include "drivers/i_filesystem.h"

namespace openflash
{
    namespace esp32
    {
        class mock_filesystem : public i_filesystem
        {
        private:
            bool _ready;
            std::string _output_path;
            std::string _input_path;

        public:
            mock_filesystem();
            virtual bool ready() const;
            virtual bool list_directory(const std::string &path, std::vector<file_entry> &entries);
            virtual bool read_rom_header(const std::string &path, std::vector<uint8_t> &header);
            virtual bool exists(const std::string &path);
            virtual bool create_file(const std::string &path);
            virtual bool append_file(const uint8_t *data, size_t size);
            virtual bool close_file();
            virtual bool rename_file(const std::string &from, const std::string &to);
            virtual void remove_file(const std::string &path);
            virtual bool open_file(const std::string &path, uint32_t &size);
            virtual bool read_file(uint32_t offset, uint8_t *data, size_t size);

            // Files used by the tests, and the space left before writes fail.
            std::map<std::string, std::vector<uint8_t>> files;
            size_t free_space = 1024 * 1024;
        };
    }
}

#endif // MOCK_FILESYSTEM_H