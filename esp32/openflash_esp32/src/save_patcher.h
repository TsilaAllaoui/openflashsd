#ifndef SAVE_PATCHER_H
#define SAVE_PATCHER_H

#include <cstdint>
#include <memory>

#include <gbasave/streaming.h>

#include "drivers/i_filesystem.h"

namespace openflash
{
    namespace esp32
    {
        // Changes a game while it is sent to the GBA, so that it saves inside the flash chip or in the
        // FRAM of the cartridge. libgbasave finds the save code and decides where everything goes. This class
        // only reads the file for it and keeps the result.
        class save_patcher
        {
        public:
            enum class state
            {
                IDLE,
                CHECKING,
                READY,
                NO_SAVE,
                UNSUPPORTED,
                READ_ERROR
            };

        private:
            struct analysis;
            struct patch;
            struct fram_patch;

            i_filesystem &_filesystem;
            state _state = state::IDLE;
            GbasaveNorSaveTarget _target = {};
            uint16_t _buttons = 0;
            std::unique_ptr<analysis> _analysis; // Only while checking
            std::unique_ptr<patch> _patch;       // Only when ready
            std::unique_ptr<fram_patch> _fram_patch;
            bool _fram = false;

            state start_check(uint32_t file_size);
            state continue_check(uint32_t file_size);
            state finish_check();
            state prepare_fram(const SfwSavePlan &found, uint32_t file_size, const char *source);
            bool should_save();
            int complete_flash1m();
            bool find_known_space(uint32_t size, uint32_t &offset);
            bool find_blank_space(const SfwSavePlan &found, uint32_t file_size, uint32_t size, uint32_t &offset);

        public:
            explicit save_patcher(i_filesystem &filesystem);
            ~save_patcher();

            void reset();

            // Checks the next part of the open file. The state stays CHECKING until the whole file was
            // read. Another target starts again, the same one just returns the finished result.
            // buttons: KEYINPUT value that saves in games without an automatic save.
            state check(uint32_t file_size, const GbasaveNorSaveTarget &target, uint16_t buttons);

            // The same for cartridges with 128 KiB of FRAM in two banks, like the S29GL01GS ones.
            state check_fram(uint32_t file_size);

            // Null unless check() returned READY.
            const GbasaveNorPatchPlan *plan() const;

            // Null unless check_fram() returned READY.
            const GbasaveSaveMemoryPatchPlan *fram_plan() const;

            // Changes one part of the file. False when that is not possible.
            bool apply(uint32_t offset, uint8_t *data, uint32_t size) const;
        };
    }
}

#endif // SAVE_PATCHER_H
