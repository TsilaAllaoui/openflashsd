#ifndef PROCESS_INFO_API_H
#define PROCESS_INFO_API_H

#include "bn_optional.h"
#include "bn_string.h"
#include "bn_string_view.h"
#include "bn_timer.h"

#include "constants.h"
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
                bool _loading;
                bool _response_ready;
#ifdef USEMOCK
                int _mock_frames;
#else
                enum class step
                {
                    IDLE,
                    BEGIN,
                    WRITE,
                    END
                };

                bn::timer _timer;
                step _step = step::IDLE;
                save_type _save_type = save_type::NONE;
                uint32_t _size = 0;
                uint32_t _offset = 0;
                int _elapsed_seconds = 0;
                int _frames_left = 0;
                int _attempts_left = 0;
                uint8_t _request_sequence = 0;
                bool _changed = false;

                int block_size() const;
                void go_to(step next_step);
                void send_request();
                void handle_reply();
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
                // Also stops a running backup and makes the ESP32 delete the partial file.
                void request_process_infos_reset();
            };
        }
    }
}

#endif // PROCESS_INFO_API_H
