#include "save_info_api.h"

namespace openflash
{
    namespace gba
    {
        namespace api
        {
            save_info_api &save_info_api::instance()
            {
                static save_info_api api;
                return api;
            }

            bn::optional<save_infos> save_info_api::get_current_save_infos(const file_entry &file)
            {
#ifdef USEMOCK
                _current_save_infos.emplace(file, save_type::FLASH_128K);
#else
                // The cartridge decides which size is right, see process_info_api.
                _current_save_infos.emplace(file, save_type::UNKNOWN);
#endif
                return _current_save_infos;
            }
        }
    }
}