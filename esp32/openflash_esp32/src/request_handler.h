#ifndef PACKET_HANDLER_H
#define PACKET_HANDLER_H

#include <string>
#include <vector>

#include "protocol.h"
#include "drivers/i_filesystem.h"

namespace openflash
{
    namespace esp32
    {
        class request_handler
        {
        private:
            i_filesystem &_filesystem;

            // Backup being received. It is written to _temporary_path until it is complete.
            std::string _final_path;
            std::string _temporary_path;
            uint32_t _file_size = 0;
            uint32_t _written = 0;
            bool _receiving = false;
            status _end_status = status::ERROR;

            std::string free_path(const std::string &path);
            void discard_file();

        public:
            request_handler(i_filesystem &filesystem);
            std::vector<protocol> handle(const protocol &request);
            void handle_ping(std::vector<uint8_t> &payload);
            void handle_get_cart_infos(std::vector<uint8_t> &payload);
            void handle_list_files(const protocol &request, std::vector<protocol> &responses);
            void handle_get_rom_info(const protocol &request, std::vector<uint8_t> &payload);
            status handle_begin_file(const protocol &request);
            status handle_write_file(const protocol &request);
            status handle_end_file();
            void handle_debug(const protocol &request, std::vector<uint8_t> &response);
        };
    }
}

#endif // PACKET_RESPONDER_H