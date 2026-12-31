#ifndef FILE_READER_H
#define FILE_READER_H

#include <cstdint>
#include <string>

#include "drivers/i_filesystem.h"

namespace openflash
{
    namespace esp32
    {
        // Only one file can be open for reading, and terminal commands may come at any time. So every
        // part of the ESP32 names the file it wants to read, and this opens it again when needed.
        class file_reader
        {
        private:
            i_filesystem &_filesystem;
            std::string _open_path;
            uint32_t _size = 0;

        public:
            explicit file_reader(i_filesystem &filesystem) :
                _filesystem(filesystem)
            {
            }

            bool use(const std::string &path)
            {
                if (path == _open_path && !path.empty())
                    return true;

                _open_path = _filesystem.open_file(path, _size) ? path : "";
                return !_open_path.empty();
            }

            bool read(const std::string &path, uint32_t offset, void *data, uint32_t size)
            {
                return use(path) && _filesystem.read_file(offset, static_cast<uint8_t *>(data), size);
            }

            // Of the open file.
            uint32_t size() const
            {
                return _size;
            }

            // Needed when a file was replaced by a new one with the same name.
            void forget()
            {
                _open_path.clear();
            }
        };
    }
}

#endif // FILE_READER_H
