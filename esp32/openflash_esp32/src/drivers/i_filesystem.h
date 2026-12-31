#ifndef FILESYSTEM_H
#define FILESYSTEM_H

#include <string>
#include <vector>

#include "../interfaces/file_entry.h"

namespace openflash
{
    namespace esp32
    {
        class i_filesystem
        {
        public:
            virtual ~i_filesystem() = default;
            virtual bool ready() const = 0;
            virtual bool list_directory(const std::string &path, std::vector<file_entry> &entries) = 0;
            virtual bool read_rom_header(const std::string &path, std::vector<uint8_t> &header) = 0;

            virtual bool exists(const std::string &path) = 0;
            // Only one file is open for writing at a time. Missing parent folders are created.
            virtual bool create_file(const std::string &path) = 0;
            virtual bool append_file(const uint8_t *data, size_t size) = 0;
            // False if the stored file is shorter than what was appended, for example on a full card.
            virtual bool close_file() = 0;
            virtual bool rename_file(const std::string &from, const std::string &to) = 0;
            virtual void remove_file(const std::string &path) = 0;

            // Only one file is open for reading at a time.
            virtual bool open_file(const std::string &path, uint32_t &size) = 0;
            virtual bool read_file(uint32_t offset, uint8_t *data, size_t size) = 0;
        };
    }
}

#endif