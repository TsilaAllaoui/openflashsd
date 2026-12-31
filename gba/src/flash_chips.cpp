#include "flash_chip.h"
#include "m36_flash.h"
#include "s29_flash.h"

namespace openflash
{
    namespace gba
    {
        namespace
        {
            m36_flash m36;
            s29_flash s29;

            // Every supported chip.
            flash_chip *const chips[] = {&m36, &s29};
        }

        flash_chip *find_flash_chip()
        {
            for (flash_chip *chip : chips)
                if (chip->detect())
                    return chip;

            return nullptr;
        }

        multi_game_chip *find_multi_game_chip()
        {
            flash_chip *chip = running_from_cartridge() ? nullptr : find_flash_chip();
            return chip ? chip->multi_game() : nullptr;
        }

        bool running_from_cartridge()
        {
            return reinterpret_cast<uintptr_t>(&running_from_cartridge) >= 0x08000000;
        }
    }
}
