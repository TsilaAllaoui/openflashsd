#ifndef PROCESS_INFO_API_H
#define PROCESS_INFO_API_H

#include "bn_optional.h"
#include "bn_string.h"
#include "bn_string_view.h"
#include "bn_timer.h"

#include "cart_content.h"
#include "cart_layout.h"
#include "cart_plan.h"
#include "common.h"
#include "constants.h"
#include "flash_chip.h"
#include "process_infos.h"
#include "save_infos.h"

namespace openflash
{
    namespace gba
    {
        namespace api
        {
            class process_info_api
            {
            private:
                process_info_api();

                bn::optional<process_infos> _current_process_infos;
                bn::string<max_file_path_character> _file_path;
                bn::string_view _error;
                bn::string_view _question;
                bn::string_view _result;
                bool _loading;
                bool _response_ready;
#ifdef USEMOCK
                int _mock_frames;
#else
                enum class step
                {
                    IDLE,

                    // Multi-game cartridges, see multi_cart.h
                    OPEN_CART,
                    PLAN,
                    CLOSE_CART,

                    // Backup to the SD card
                    BEGIN,
                    WRITE,
                    END,

                    // Flashing from the SD card
                    OPEN,
                    PATCH, // The ESP32 prepares the game to save in the flash chip
                    ASK,   // Waiting for the answer to get_question()
                    READ,
                    PROGRAM,
                    WAIT_FOR_ERASE, // Everything that fits into memory has been read

                    ERASE_RANGE // Without writing something there
                };

                bn::timer _timer;
                step _step = step::IDLE;
                save_type _save_type = save_type::NONE;
                uint32_t _size = 0;
                uint32_t _offset = 0;
                int _elapsed_seconds = 0;
                int _frames_left = 0;
                int _attempts_left = 0;
                int _block_size = 0;
                int _clock_index = 0; // In fast_clocks_khz, past its end the UART is used
                int _fast_failures = 0;
                openflash::command _request_command = openflash::command::BEGIN_FILE;
                uint8_t _request_sequence = 0;
                bool _changed = false;

                // Part of the ROM file waiting in memory. More is read while the chip erases.
                uint32_t _buffer_start = 0;
                uint32_t _buffer_end = 0;

                flash_chip *_chip = nullptr;
                cart_content::checksum _block_checksum;
                int _erases_left = 0; // For the current flash block
                int _erase_start = 0;
                int _write_start = 0;
                bool _erasing = false;
                bool _data_damaged = false; // The last fast block from the ESP32 must not be used

                // Where a game that saves in the flash chip was changed. All 0 for other games.
                struct save_layout
                {
                    uint32_t code_start = 0;
                    uint32_t code_end = 0;
                    uint32_t area_size = 0;
                    int area_count = 0;
                    uint32_t areas[openflash::max_save_areas] = {};
                };

                save_layout _save;
                uint32_t _file_end = 0;
                int _save_area = 0; // Next one to erase
                bool _patch_saves = true;
                bool _checking_save = false;

                // The progress bar moves from _progress_start to _progress_end while _total bytes are
                // processed. _done holds the finished parts, the current one began at _part_start.
                uint32_t _total = 0;
                uint32_t _done = 0;
                uint32_t _part_start = 0;
                uint32_t _already_blank = 0; // Erasing these took no time, so they do not count as speed
                int _progress_start = 0;
                int _progress_end = 100;

                bool _multi_cart = false;
                cart_plan _plan;
                int _part = 0; // Next one of the plan
                process_status _part_status = process_status::WRITING_CART;
                bool _writing_save = false;    // The current part is the FRAM
                bool _check_list = false;      // The next data for address 0 is a new game list
                bool _confirming_plan = false; // get_question() is about the plan of the ESP32
                bool _plan_confirmed = false;
                uint32_t _file_start = 0; // Address of the first byte of the file, for a restored save
                bn::string<openflash::max_message_size> _message; // An error with changing text

                void set_status(process_status status);
                bool fast() const;
                void fast_block_arrived();
                void fast_block_failed();
                void start_backup(process_type type);
                void start_flashing();
                bool start_multi_cart(process_type type);
                bool new_game_fits();
                openflash::cart_action get_cart_action() const;
                uint32_t get_chosen_game() const;
                void start_cart_session();
                void begin_cart_process();
                void read_content(uint32_t offset, uint8_t *data, int size);
                void backup_complete();
                void read_cart_plan();
                void next_part();
                void write_save_range(uint32_t size);
                void write_save_data();
                void finish_cart_session();
                void complete();
                void set_progress_range(int start, int end, uint32_t total);
                uint32_t moved() const;
                bool receive_reply();
                void update_progress();
                void read_save_layout();
                bool save_layout_fits() const;
                void ask(const bn::string_view &question);
                void check_installed_game();
                void erase_next_save_area();
                void erase_range(uint32_t start, uint32_t end);
                void erase_next_block();
                void finish_range();
                void start_writing();
                void write_range(uint32_t start, uint32_t end);
                uint32_t data_end(const flash_block &block) const;
                void skip_unused_blocks();
                uint32_t read_limit() const;
                erase_status wait_for_erase(uint32_t offset);
                void next_flash_step();
                void flash_data();
                bool start_erase(uint32_t block, const bn::string_view &error);
                void erase_block(uint32_t block, const bn::string_view &error);
                void retry_block(uint32_t block, const bn::string_view &error);
                bool run_step();
                void go_to(step next_step);
                int prepare_request(openflash::command &command, const uint8_t *&fast_data);
                int prepare_plan_request();
                int prepare_write(openflash::command &command, const uint8_t *&fast_data);
                int prepare_read(openflash::command &command);
                void send_request();
                void handle_reply();
                void read_message(int offset);
                bool handle_problem(openflash::status reply);
                void file_opened();
                void data_arrived();
                void fail(const bn::string_view &error);
#endif

            public:
                ~process_info_api() = default;
                static process_info_api &instance();
                void start_process(process_type type);
                void request_process_infos();
                void update();
                bool response_available() const;
                const process_infos &get_process_infos_response() const;
                // Path chosen by the ESP32, empty until it is known.
                const bn::string_view get_file_path() const;
                // Message to show when the process stopped, empty while everything is fine.
                const bn::string_view &get_error() const;
                // Set while the process waits for a decision. Nothing was written yet. Continue with
                // accept_question() or stop with request_process_infos_reset().
                const bn::string_view &get_question() const;
                void accept_question();
                // Message to show at 100%, empty for the usual one.
                const bn::string_view &get_result() const;
                // Also stops the running process. The ESP32 then deletes a partial backup.
                void request_process_infos_reset();
            };
        }
    }
}

#endif // PROCESS_INFO_API_H
