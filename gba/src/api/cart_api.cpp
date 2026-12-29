#include "cart_api.h"
#include "bn_assert.h"

#include "cart_reader.h"
#include "crc16.h"
#include "rom_info_api.h"

#ifdef USEMOCK
#include "bn_random.h"
#include "mock/mocks.h"
#endif

namespace openflash
{
    namespace gba
    {
        namespace api
        {
#ifdef USEMOCK
        namespace
        {
            bn::random cart_random;
        }
#endif

        cart_api::cart_api()
            : _current_cart_infos(),
              _loading(false),
              _response_ready(false)
#ifdef USEMOCK
              , _mock_frames(0)
#endif
        {
        }

        cart_api &cart_api::instance()
        {
            static cart_api api;
            return api;
        }

        void cart_api::request_cart_infos([[maybe_unused]] bool identify)
        {
            _current_cart_infos.reset();
            _loading = true;
            _response_ready = false;
#ifdef USEMOCK
            _mock_frames = 15;
#else
            _identify = identify;
            _scan_offset = 0;
#endif
        }

        void cart_api::update()
        {
            if (!_loading)
                return;

#ifdef USEMOCK
            if (_mock_frames > 0)
            {
                _mock_frames--;
                return;
            }

            _current_cart_infos.emplace();
            int random_rom_infos_index = cart_random.get_int(mock::mock_roms_infos.size());
            const auto &file = mock::mock_roms_infos[random_rom_infos_index];
            auto header = mock::get_gba_header(file.path);
            _current_cart_infos->cart_rom_infos = mock::get_gba_file_info(header.data());
            _current_cart_infos->name = "M36L0T735";
            _current_cart_infos->rom_size = 16 * 1024 * 1024;
            _loading = false;
            _response_ready = true;
#else
            // The cartridge sits in the GBA slot, which the ESP32 cannot see, so read it here.
            if (!_current_cart_infos.has_value())
            {
                uint8_t header[rom_header_size];
                cart_reader::read_rom(0, header, rom_header_size);

                _current_cart_infos.emplace();
                _current_cart_infos->cart_rom_infos = parse_rom_header(header);

                if (!_current_cart_infos->cart_rom_infos.header_valid)
                {
                    _current_cart_infos->name = "Empty or not detected";
                    _identify = false;
                }
                else
                {
                    _current_cart_infos->name = _current_cart_infos->cart_rom_infos.name;
                }

                if (_identify)
                {
                    const uint16_t header_crc = calculate_crc16(header, rom_header_size);

                    if (_known_rom_size == 0 || header_crc != _known_header_crc)
                    {
                        _known_header_crc = header_crc;
                        _known_rom_size = 0;
                        _known_save_type = save_type::NONE;
                        _current_cart_infos->rom_size = cart_reader::find_rom_size();
                        return;
                    }

                    _current_cart_infos->rom_size = _known_rom_size;
                    _current_cart_infos->cart_rom_infos.savetype = _known_save_type;
                }
            }
            else
            {
                // A part of the ROM per frame, so the screen stays alive during the search.
                const uint32_t rom_size = _current_cart_infos->rom_size;
                const uint32_t end = _scan_offset + 128 * 1024 < rom_size ? _scan_offset + 128 * 1024 : rom_size;
                const auto found = cart_reader::find_save_type(_scan_offset, end);
                _scan_offset = end;

                if (!found.has_value() && end < rom_size)
                    return;

                if (found.has_value())
                    _known_save_type = found.value() == save_type::EEPROM_8K ? cart_reader::find_eeprom_type()
                                                                            : found.value();

                _known_rom_size = rom_size;
                _current_cart_infos->cart_rom_infos.savetype = _known_save_type;
            }

            _loading = false;
            _response_ready = true;
#endif
        }

        bool cart_api::response_available() const
        {
            return _response_ready && _current_cart_infos.has_value();
        }

        const cart_infos &cart_api::get_cart_infos_response() const
        {
            if (!_current_cart_infos.has_value())
                BN_ERROR("Cart infos is nullopt");

            return *_current_cart_infos;
        }
        }
    }
}