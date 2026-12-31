#include <Arduino.h>
#include <FS.h>
#include <SD.h>
#include <SPI.h>
#include <ff.h>

#include <filesystem>

#include "../protocol.h"
#include "sd_filesystem.h"
#include "../interfaces/file_entry.h"
#include "../config/config.h"

namespace openflash
{
    namespace esp32
    {
        constexpr int SD_SCK = 0;
        constexpr int SD_MISO = 1;
        constexpr int SD_MOSI = 3;
        constexpr int SD_CS = 10;
        constexpr uint32_t SD_BOOTSTRAP_FREQUENCY = 8000000;

        file_type sd_filesystem::get_file_type(const std::string &path, bool is_directory)
        {
            if (is_directory)
                return file_type::FOLDER;

            if (path.size() >= 4 && path.compare(path.size() - 4, 4, ".gba") == 0)
                return file_type::GBA_FILE;

            if (path.size() >= 4 && path.compare(path.size() - 4, 4, ".sav") == 0)
                return file_type::SAVE_FILE;

            if (path.size() >= 4 && path.compare(path.size() - 4, 4, ".ofc") == 0)
                return file_type::CART_BACKUP_FILE;

            return file_type::NORMAL_FILE;
        }

        bool load_config(const char *path)
        {
            File file = SD.open(path, FILE_READ);

            if (!file)
                return false;

            while (file.available())
            {
                String line = file.readStringUntil('\n');
                line.trim();

                if (line.length() == 0 || line.startsWith("#"))
                    continue;

                int separator = line.indexOf('=');

                if (separator < 0)
                    continue;

                String key = line.substring(0, separator);
                String value = line.substring(separator + 1);

                key.trim();
                value.trim();

                if (key == "max_payload_size")
                {
                    const long parsed_value = value.toInt();

                    if (parsed_value > 0 && parsed_value <= openflash::max_payload_size)
                        config.max_payload_size = static_cast<uint32_t>(parsed_value);
                }
                else if (key == "max_sd_frequency")
                {
                    const long parsed_value = value.toInt();

                    if (parsed_value > 0)
                        config.max_sd_frequency = static_cast<uint32_t>(parsed_value);
                }
            }

            file.close();
            return true;
        }

        bool sd_filesystem::begin()
        {
            SPI.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);

            _ready = SD.begin(SD_CS, SPI, SD_BOOTSTRAP_FREQUENCY);

            if (!_ready)
            {
                Serial.println("SD card not ready!");
                return false;
            }

            if (SD.cardType() == CARD_NONE)
            {
                Serial.println("Unknown SD card type!");
                _ready = false;
                return false;
            }

            load_config("/openflash.cfg");

            if (config.max_sd_frequency != SD_BOOTSTRAP_FREQUENCY)
            {
                SD.end();
                _ready = SD.begin(SD_CS, SPI, config.max_sd_frequency);

                if (!_ready)
                    _ready = SD.begin(SD_CS, SPI, SD_BOOTSTRAP_FREQUENCY);
            }

            if (!_ready || SD.cardType() == CARD_NONE)
            {
                Serial.println("Error mounting SD card!");
                _ready = false;
                return false;
            }

            return true;
        }

        bool sd_filesystem::ready() const
        {
            return _ready;
        }

        bool sd_filesystem::list_directory(const std::string &path, std::vector<file_entry> &entries)
        {
            Serial.print("Listing files in SD card in path: ");
            for (auto &c : path)
                Serial.print(static_cast<char>(c));
            Serial.println();
            entries.clear();

            if (!_ready || path.empty())
                return false;

            // Arduino's directory API drops the file size, and opening every file to ask for it
            // is slow. FatFs returns name, type and size together from the directory table.
            // The SD card is the only FatFs drive, so it is always drive 0.
            FF_DIR directory;

            if (f_opendir(&directory, ("0:" + path).c_str()) != FR_OK)
            {
                Serial.print("Can't open folder: ");
                Serial.println(path.c_str());
                return false;
            }

            const std::string prefix = path.back() == '/' ? path : path + "/";
            FILINFO info;
            FRESULT result;

            while ((result = f_readdir(&directory, &info)) == FR_OK && info.fname[0] != '\0')
            {
                const bool is_directory = (info.fattrib & AM_DIR) != 0;

                file_entry entry;
                entry.path = prefix + info.fname;
                entry.type = get_file_type(entry.path, is_directory);
                entry.size = is_directory ? 0 : static_cast<uint32_t>(info.fsize);
                entries.emplace_back(std::move(entry));
            }

            f_closedir(&directory);

            if (result != FR_OK)
            {
                Serial.println("SD card read error while listing");
                return false;
            }

            Serial.print("Files found count: ");
            Serial.println(entries.size());

            return true;
        }

        bool sd_filesystem::read_rom_header(const std::string &path, std::vector<uint8_t> &header)
        {
            File file = SD.open(path.c_str(), FILE_READ);

            if (!file || file.isDirectory())
                return false;

            header.resize(rom_header_size);
            const size_t count = file.read(header.data(), header.size());
            file.close();

            return count == header.size();
        }

        bool sd_filesystem::exists(const std::string &path)
        {
            return SD.exists(path.c_str());
        }

        bool sd_filesystem::create_file(const std::string &path)
        {
            _output_path = path;
            _output_size = 0;
            _output = SD.open(path.c_str(), FILE_WRITE, true);
            return static_cast<bool>(_output);
        }

        bool sd_filesystem::append_file(const uint8_t *data, size_t size)
        {
            const size_t written = _output.write(data, size);
            _output_size += written;
            return written == size;
        }

        bool sd_filesystem::close_file()
        {
            _output.close();

            // Writes are buffered, so a full card can go unnoticed until the file is closed.
            File check = SD.open(_output_path.c_str(), FILE_READ);
            return check && check.size() == _output_size;
        }

        bool sd_filesystem::rename_file(const std::string &from, const std::string &to)
        {
            return SD.rename(from.c_str(), to.c_str());
        }

        void sd_filesystem::remove_file(const std::string &path)
        {
            SD.remove(path.c_str());
        }

        bool sd_filesystem::open_file(const std::string &path, uint32_t &size)
        {
            _input = SD.open(path.c_str(), FILE_READ);

            if (!_input || _input.isDirectory())
                return false;

            size = static_cast<uint32_t>(_input.size());
            return true;
        }

        bool sd_filesystem::read_file(uint32_t offset, uint8_t *data, size_t size)
        {
            if (!_input || (_input.position() != offset && !_input.seek(offset)))
                return false;

            return _input.read(data, size) == size;
        }
    }
}
