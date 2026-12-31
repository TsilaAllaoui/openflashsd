#ifndef GAME_FIXES_H
#define GAME_FIXES_H

#include <cstdint>
#include <vector>

#include "drivers/i_filesystem.h"

namespace openflash
{
    namespace esp32
    {
        // Small changes that some games need to run on S29GL01GS cartridges, the same ones as in GBABR.
        // Without them these games stop with a black screen. The save does not depend on them.
        class game_fixes
        {
        private:
            struct change
            {
                uint32_t offset;
                std::vector<uint8_t> bytes;
            };

            std::vector<change> _changes;

        public:
            // Searches the open file. header: its first rom_header_size bytes. False when the file
            // cannot be read.
            bool find(i_filesystem &filesystem, uint32_t file_size, const uint8_t *header);

            // Changes one part of the game.
            void apply(uint32_t offset, uint8_t *data, uint32_t size) const;
        };
    }
}

#endif // GAME_FIXES_H
