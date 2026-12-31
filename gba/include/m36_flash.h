#ifndef M36_FLASH_H
#define M36_FLASH_H

#include "flash_chip.h"

namespace openflash
{
    namespace gba
    {
        // ST M36L0T7050 (ID 0020/88C4), a common reproduction cartridge with 16 MiB.
        // The rules come from GBABR, where they were proven on real cartridges.
        class m36_flash final : public flash_chip
        {
        public:
            const flash_chip_info &info() const override;
            flash_block find_block(uint32_t offset) const override;
            BN_CODE_IWRAM bool detect() override;
            uint32_t map(uint32_t offset) override;
            BN_CODE_IWRAM bool start_erase(uint32_t offset) override;
            BN_CODE_IWRAM erase_status get_erase_status(uint32_t offset) override;
            BN_CODE_IWRAM bool program(uint32_t offset, const uint32_t *data, int size) override;
            void use_safe_writes() override;
            const flash_error &get_last_error() const override;
        };
    }
}

#endif // M36_FLASH_H
