#ifndef S29_FLASH_H
#define S29_FLASH_H

#include "flash_chip.h"

namespace openflash
{
    namespace gba
    {
        // Spansion S29GL01GS (ID 0001/227E/2228/2201) with 128 MiB, and the mapper and 128 KiB of FRAM
        // that come with it. The rules come from GBABR, where they were proven on real cartridges.
        //
        // The GBA sees one bank of 32 MiB. The mapper is controlled by writes to bytes 2 to 5 of the
        // save memory, which also changes the saved game there. lock() ends this and puts the bytes
        // back. After that, only turning the GBA off allows another bank.
        class s29_flash final : public multi_game_chip
        {
        public:
            const flash_chip_info &info() const override;
            flash_block find_block(uint32_t offset) const override;
            BN_CODE_IWRAM bool detect() override;
            BN_CODE_IWRAM uint32_t map(uint32_t offset) override;
            BN_CODE_IWRAM bool start_erase(uint32_t offset) override;
            BN_CODE_IWRAM erase_status get_erase_status(uint32_t offset) override;
            BN_CODE_IWRAM bool program(uint32_t offset, const uint32_t *data, int size) override;
            void use_safe_writes() override;
            const flash_error &get_last_error() const override;

            BN_CODE_IWRAM bool open() override;
            BN_CODE_IWRAM bool lock(const uint8_t *bytes) override;
            bool is_locked() const override;

            // The FRAM has two banks of 64 KiB.
            BN_CODE_IWRAM void read_fram(uint32_t offset, uint8_t *data, int size) override;
            BN_CODE_IWRAM void write_fram(uint32_t offset, const uint8_t *data, int size) override;
        };
    }
}

#endif // S29_FLASH_H
