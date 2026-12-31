#ifndef CART_API_H
#define CART_API_H

#include "cart_infos.h"
#include "bn_optional.h"

namespace openflash
{
    namespace gba
    {
        namespace api
        {
            class cart_api
            {
            private:
                bn::optional<cart_infos> _current_cart_infos;
                bool _loading;
                bool _response_ready;
#ifdef USEMOCK
            int _mock_frames;
#else
            // Identifying a cartridge means reading its whole ROM, so remember the last one.
            save_type _known_save_type = save_type::UNKNOWN;
            uint32_t _known_rom_size = 0;
            uint32_t _scan_offset = 0;
            uint16_t _known_header_crc = 0;
            bool _identify = false;

            bool read_multi_cart();
#endif

            cart_api();

        public:
            ~cart_api() = default;
            static cart_api &instance();
            // identify = false skips the ROM size and save type, which can take several seconds.
            void request_cart_infos(bool identify = true);
            void update();
            bool response_available() const;
            const cart_infos &get_cart_infos_response() const;
            // Call when the content of the cartridge changes.
            void forget_cart();
            };
        }
    }
}

#endif // CART_API_H
