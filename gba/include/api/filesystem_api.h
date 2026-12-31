#ifndef FILESYSTEM_API_H
#define FILESYSTEM_API_H

#include "bn_optional.h"
#include "bn_vector.h"

#include "common.h"
#include "file_entry.h"

namespace openflash
{
    namespace gba
    {
        namespace api
        {
            class filesystem_api
            {
            private:
                filesystem_api();
                ~filesystem_api() = default;

                static filesystem_api _instance;

                bn::vector<file_entry, max_file_count> _files;
                bn::optional<file_type> _file_filter;
                bool _loading;
                bool _response_ready;
                bool _files_missing;
#ifdef USEMOCK
                int _mock_frames;
#else
                bn::string<max_file_path_character> _path;
                int _received_count;
                int _frames_left;
                int _attempts_left;
                uint8_t _request_sequence;

                void send_request();
                void retry();
                void finish();
                bool add_files();
#endif

            public:
                static filesystem_api &instance();
                void request_files(bn::optional<file_type> file_filter, const bn::string_view &payload);
                void update();
                bool response_available() const;

                // True when the folder has more files than get_files_response() returns.
                bool files_missing() const;
                const bn::vector<file_entry, max_file_count> &get_files_response() const;
            };
        }
    }
}

#endif // FILESYSTEM_API_H
