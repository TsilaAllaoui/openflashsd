#ifndef REQUEST_HANDLER_H
#define REQUEST_HANDLER_H

#include <string>
#include <vector>

#include "cart_manager.h"
#include "file_reader.h"
#include "protocol.h"
#include "save_patcher.h"
#include "drivers/i_fast_link.h"
#include "drivers/i_filesystem.h"

namespace openflash
{
    namespace esp32
    {
        class request_handler
        {
        private:
            i_filesystem &_filesystem;
            i_fast_link *_fast_link;

            // Backup being received. It is written to _temporary_path until it is complete.
            std::string _final_path;
            std::string _temporary_path;
            uint32_t _file_size = 0;
            uint32_t _written = 0;
            bool _receiving = false;
            bool _receiving_cart = false; // A backup of a multi-game cartridge
            status _end_status = status::ERROR;
            std::string _previous_path; // Last complete backup

            // File being sent to the GBA. The size is 0 when there is none.
            uint32_t _input_size = 0;
            std::string _input_path;
            file_reader _reader;
            save_patcher _save_patcher;
            cart_manager _cart;

            std::string free_path(const std::string &path);
            void discard_file();
            status store_block(uint32_t offset, const uint8_t *data, uint32_t size);
            status load_block(uint32_t offset, uint8_t *data, uint32_t size);

            // One for each command, see common.h. They fill in what follows after the status.
            std::vector<protocol> handle_list_files(const protocol &request);
            status handle_get_rom_info(const protocol &request, std::vector<uint8_t> &data);
            status handle_begin_file(const protocol &request, std::vector<uint8_t> &data);
            status handle_write_file(const protocol &request);
            status handle_write_fast(const protocol &request);
            status handle_end_file();
            status handle_open_file(const protocol &request, std::vector<uint8_t> &data);
            status handle_patch_save(const protocol &request, std::vector<uint8_t> &data);
            status handle_read_file(const protocol &request, std::vector<uint8_t> &data);
            status handle_read_fast(const protocol &request);
            status handle_open_cart(const protocol &request, std::vector<uint8_t> &data);
            status handle_plan_cart(const protocol &request, std::vector<uint8_t> &data);

        public:
            request_handler(i_filesystem &filesystem, i_fast_link *fast_link = nullptr);
            std::vector<protocol> handle(const protocol &request);
            cart_manager &get_cart_manager(); // For the terminal
        };
    }
}

#endif // REQUEST_HANDLER_H
